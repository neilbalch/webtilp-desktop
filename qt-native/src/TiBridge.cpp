#include "TiBridge.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QColor>
#include <QImage>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QStringList>

extern "C" {
#include <ticables.h>
#include <ticalcs.h>
#include <tifiles.h>
#include <ticonv.h>
#include <dusb_cmd.h>
#include <keys83p.h>
#include <types84p.h>
#include <libusb.h>
}

#include <glib.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <unistd.h>

struct TiBridge::NativeState {
    CableHandle *cable = nullptr;
    CalcHandle *calc = nullptr;
    CalcUpdate update{};
};

namespace {

TiBridge *g_bridge = nullptr;

QString tiError(int err, int side) // 0 cable, 1 calc, 2 files
{
    char *message = nullptr;
    if (side == 1) {
        ticalcs_error_get(err, &message);
    } else if (side == 2) {
        tifiles_error_get(err, &message);
    } else {
        ticables_error_get(err, &message);
    }
    QString text = message ? QString::fromUtf8(message) : QStringLiteral("error %1").arg(err);
    if (message) {
        if (side == 1) {
            ticalcs_error_free(message);
        } else if (side == 2) {
            tifiles_error_free(message);
        } else {
            ticables_error_free(message);
        }
    }
    return text;
}

constexpr uint16_t kTiVid = 0x0451;

struct TiUsbScan {
    int tiVisible = 0;
    int openOk = 0;
    int accessDenied = 0;
    int busy = 0;
    int otherFail = 0;
    QStringList lines;
};

QString libusbErrName(int code)
{
    const char *name = libusb_error_name(code);
    return name ? QString::fromUtf8(name) : QStringLiteral("code %1").arg(code);
}

QString sysfsIfaceDriverHint(uint8_t bus, uint8_t addr)
{
    // Best-effort: find .../bus-port... matching busnum/devnum and report iface0 driver.
    const QString globPath = QStringLiteral("/sys/bus/usb/devices");
    QDir dir(globPath);
    const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : entries) {
        const QString base = dir.filePath(name);
        QFile busf(base + QStringLiteral("/busnum"));
        QFile addrf(base + QStringLiteral("/devnum"));
        if (!busf.open(QIODevice::ReadOnly) || !addrf.open(QIODevice::ReadOnly)) {
            continue;
        }
        const int b = QString::fromUtf8(busf.readAll()).trimmed().toInt();
        const int a = QString::fromUtf8(addrf.readAll()).trimmed().toInt();
        if (b != bus || a != addr) {
            continue;
        }
        QFile cfg(base + QStringLiteral("/bNumConfigurations"));
        QString configs = QStringLiteral("?");
        if (cfg.open(QIODevice::ReadOnly)) {
            configs = QString::fromUtf8(cfg.readAll()).trimmed();
        }
        const QString iface = base + QStringLiteral(":1.0");
        const QFileInfo drv(iface + QStringLiteral("/driver"));
        if (drv.exists()) {
            return QStringLiteral("sysfs %1 configs=%2 iface0 driver=%3")
                .arg(name, configs, drv.symLinkTarget());
        }
        return QStringLiteral("sysfs %1 configs=%2 iface0 driver=(none)").arg(name, configs);
    }
    return QStringLiteral("sysfs: device not found");
}

TiUsbScan scanTiUsbDevices()
{
    // Descriptor-only scan — do NOT libusb_open here. Opening during Probe raced
    // with Connect on multi-config CE (bNumConfigurations=3) and left claim BUSY.
    TiUsbScan scan;
    libusb_context *ctx = nullptr;
    if (libusb_init(&ctx) != 0) {
        scan.lines << QStringLiteral("libusb_init failed");
        return scan;
    }

    libusb_device **list = nullptr;
    const ssize_t n = libusb_get_device_list(ctx, &list);
    if (n < 0) {
        scan.lines << QStringLiteral("libusb_get_device_list failed: %1").arg(libusbErrName(static_cast<int>(n)));
        libusb_exit(ctx);
        return scan;
    }

    for (ssize_t i = 0; i < n; ++i) {
        libusb_device *dev = list[i];
        libusb_device_descriptor desc{};
        if (libusb_get_device_descriptor(dev, &desc) != 0) {
            continue;
        }
        if (desc.idVendor != kTiVid) {
            continue;
        }

        ++scan.tiVisible;
        ++scan.openOk; // visibility only; open deferred to Connect
        const uint8_t bus = libusb_get_bus_number(dev);
        const uint8_t addr = libusb_get_device_address(dev);
        const QString node = QStringLiteral("/dev/bus/usb/%1/%2")
                                 .arg(bus, 3, 10, QLatin1Char('0'))
                                 .arg(addr, 3, 10, QLatin1Char('0'));

        QString permHint;
        if (::access(qPrintable(node), R_OK | W_OK) != 0) {
            ++scan.accessDenied;
            permHint = QStringLiteral(" node %1 not rw (errno %2)").arg(node).arg(errno);
        } else {
            permHint = QStringLiteral(" node %1 rw ok").arg(node);
        }

        scan.lines << QStringLiteral("0451:%1 bus %2 addr %3 configs=%4 — %5; %6")
                          .arg(desc.idProduct, 4, 16, QLatin1Char('0'))
                          .arg(bus)
                          .arg(addr)
                          .arg(desc.bNumConfigurations)
                          .arg(permHint)
                          .arg(sysfsIfaceDriverHint(bus, addr));
    }

    libusb_free_device_list(list, 1);
    libusb_exit(ctx);
    return scan;
}

bool waitForTiUsb(int timeoutMs)
{
    const int stepMs = 100;
    for (int waited = 0; waited <= timeoutMs; waited += stepMs) {
        libusb_device **list = nullptr;
        const ssize_t n = libusb_get_device_list(nullptr, &list);
        bool found = false;
        if (n >= 0) {
            for (ssize_t i = 0; i < n; ++i) {
                libusb_device_descriptor desc{};
                if (libusb_get_device_descriptor(list[i], &desc) == 0 && desc.idVendor == kTiVid) {
                    found = true;
                    break;
                }
            }
            libusb_free_device_list(list, 1);
        }
        if (found) {
            return true;
        }
        usleep(static_cast<useconds_t>(stepMs * 1000));
    }
    return false;
}

// Descriptor-only. Do not libusb_open here — an extra handle during Connect
// is unnecessary, and USB reset re-enumerates the CE.
QString prepareTiUsbDevice()
{
    if (!waitForTiUsb(3000)) {
        return QStringLiteral("prepare: 0451 not visible after wait");
    }

    libusb_device **list = nullptr;
    const ssize_t n = libusb_get_device_list(nullptr, &list);
    if (n < 0) {
        return QStringLiteral("prepare: get_device_list failed: %1").arg(libusbErrName(static_cast<int>(n)));
    }

    QStringList notes;
    notes << QStringLiteral("prepare: device present (descriptor-only, no extra open)");
    for (ssize_t i = 0; i < n; ++i) {
        libusb_device_descriptor desc{};
        if (libusb_get_device_descriptor(list[i], &desc) != 0 || desc.idVendor != kTiVid) {
            continue;
        }
        notes << QStringLiteral("0451:%1 configs=%2 bus=%3 addr=%4")
                     .arg(desc.idProduct, 4, 16, QLatin1Char('0'))
                     .arg(desc.bNumConfigurations)
                     .arg(libusb_get_bus_number(list[i]))
                     .arg(libusb_get_device_address(list[i]));
    }

    libusb_free_device_list(list, 1);
    return notes.join(QLatin1Char('\n'));
}

QString usbHintWhenMissing()
{
    return QStringLiteral(
        "Kernel lists no Texas Instruments USB device (0451). "
        "App cannot open a calc until `lsusb | grep -iE '0451|Texas'` shows one. "
        "Close Chrome WebTILP, power the CE ON, use the DirectLink cable, unplug/replug, "
        "then Probe again. CE DirectLink is usually 0451:e008.");
}

void update_start()
{
}

void update_stop()
{
}

void update_refresh()
{
    if (g_bridge) {
        g_bridge->reportProgressFromCallback();
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
}

void update_pbar()
{
    update_refresh();
}

void update_label()
{
    update_refresh();
}

QVector<CalcFileEntry> flattenDirlist(GNode *vars, GNode *apps, CalcModel model)
{
    QVector<CalcFileEntry> out;

    auto walk = [&](GNode *root, bool isApp, auto &&self) -> void {
        if (!root) {
            return;
        }
        for (GNode *child = g_node_first_child(root); child; child = g_node_next_sibling(child)) {
            auto *entry = static_cast<VarEntry *>(child->data);
            if (!entry) {
                self(child, isApp, self);
                continue;
            }
            // Skip pure folder nodes without payload when name empty
            if (!entry->name[0] && !isApp) {
                self(child, isApp, self);
                continue;
            }
            CalcFileEntry item;
            item.name = QString::fromUtf8(entry->name);
            item.typeId = entry->type;
            const char *typeName = tifiles_vartype2string(model, entry->type);
            item.type = typeName ? QString::fromUtf8(typeName) : QString::number(entry->type);
            item.folder = QString::fromUtf8(entry->folder);
            item.size = static_cast<qint64>(entry->size);
            item.isApp = isApp;
            if (!item.name.isEmpty()) {
                out.push_back(item);
            }
            self(child, isApp, self);
        }
    };

    walk(vars, false, walk);
    walk(apps, true, walk);
    return out;
}

QString formatMem(uint64_t bytes)
{
    if (bytes == 0) {
        return QStringLiteral("unknown");
    }
    if (bytes >= 1024ull * 1024ull) {
        return QStringLiteral("%1 MiB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    }
    if (bytes >= 1024ull) {
        return QStringLiteral("%1 KiB").arg(bytes / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 B").arg(bytes);
}

QString formatDeviceInfo(const CalcInfos &infos, uint32_t ramFree, uint32_t flashFree, bool haveMemfree)
{
    QStringList lines;
    const QString product = infos.product_name[0]
                                ? QString::fromUtf8(infos.product_name)
                                : QString::fromUtf8(ticalcs_model_to_string(infos.model));
    lines << QStringLiteral("Product: %1").arg(product);
    lines << QStringLiteral("Model: %1").arg(QString::fromUtf8(ticalcs_model_to_string(infos.model)));
    if (infos.product_id[0]) {
        lines << QStringLiteral("Product ID: %1").arg(QString::fromUtf8(infos.product_id));
    }
    if (infos.os_version[0]) {
        lines << QStringLiteral("OS: %1").arg(QString::fromUtf8(infos.os_version));
    }
    if (infos.boot_version[0]) {
        lines << QStringLiteral("Boot: %1").arg(QString::fromUtf8(infos.boot_version));
    }
    if (infos.boot2_version[0]) {
        lines << QStringLiteral("Boot2: %1").arg(QString::fromUtf8(infos.boot2_version));
    }
    if (infos.hw_version) {
        lines << QStringLiteral("Hardware: %1").arg(infos.hw_version);
    }
    if (infos.lcd_width && infos.lcd_height) {
        lines << QStringLiteral("LCD: %1×%2, %3 bpp")
                     .arg(infos.lcd_width)
                     .arg(infos.lcd_height)
                     .arg(infos.bits_per_pixel);
    }
    const uint64_t ram = haveMemfree ? ramFree : infos.ram_free;
    const uint64_t flash = haveMemfree ? flashFree : infos.flash_free;
    lines << QStringLiteral("RAM free: %1").arg(formatMem(ram));
    lines << QStringLiteral("Flash free: %1").arg(formatMem(flash));
    if (infos.ram_phys) {
        lines << QStringLiteral("RAM physical: %1").arg(formatMem(infos.ram_phys));
    }
    if (infos.flash_phys) {
        lines << QStringLiteral("Flash physical: %1").arg(formatMem(infos.flash_phys));
    }
    lines << QStringLiteral("Battery: %1").arg(infos.battery ? QStringLiteral("OK") : QStringLiteral("low / unknown"));
    if (infos.clock_speed) {
        lines << QStringLiteral("CPU: %1 MHz").arg(infos.clock_speed);
    }
    if (infos.python_on_board) {
        lines << QStringLiteral("Python: onboard");
    }
    if (infos.user_defined_id[0]) {
        lines << QStringLiteral("User ID: %1").arg(QString::fromUtf8(infos.user_defined_id));
    }
    return lines.join(QLatin1Char('\n'));
}

QString formatClock(const CalcClock &clock)
{
    return QStringLiteral("%1-%2-%3 %4:%5:%6")
        .arg(clock.year, 4, 10, QLatin1Char('0'))
        .arg(clock.month, 2, 10, QLatin1Char('0'))
        .arg(clock.day, 2, 10, QLatin1Char('0'))
        .arg(clock.hours, 2, 10, QLatin1Char('0'))
        .arg(clock.minutes, 2, 10, QLatin1Char('0'))
        .arg(clock.seconds, 2, 10, QLatin1Char('0'));
}

QString defaultTransferDir()
{
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QDir base(docs.isEmpty() ? QDir::homePath() : docs);
    const QString dest = base.filePath(QStringLiteral("WebTILP"));
    QDir().mkpath(dest);
    return dest;
}

QString tiSuffixFromHeader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray sig = file.read(8).toUpper();
    if (sig.size() < 8) {
        return {};
    }
    const QByteArray encoded = QFile::encodeName(path);
    if (sig == "**TIFL**") {
        return tifiles_file_is_os(encoded.constData()) ? QStringLiteral("8xu")
                                                       : QStringLiteral("8xk");
    }
    if (sig == "**TI73**") {
        return QStringLiteral("73p");
    }
    if (sig == "**TI82**") {
        return QStringLiteral("82p");
    }
    if (sig == "**TI85**") {
        return QStringLiteral("85p");
    }
    if (sig == "**TI86**") {
        return QStringLiteral("86p");
    }
    if (sig == "**TI89**") {
        return QStringLiteral("89p");
    }
    if (sig == "**TI92**") {
        return QStringLiteral("92p");
    }
    if (sig == "**TI92P*" || sig == "**V200**") {
        return QStringLiteral("9xp");
    }
    if (sig == "**TI83**" || sig == "**TI83F*" || sig.startsWith("**TI") || sig.startsWith("*TI")) {
        return QStringLiteral("8xp");
    }
    return {};
}

// tifiles_file_get_model() uses only the filename extension. Receive used to
// save vars as "CE2048" with no suffix, so tifiles_file_read_regular() returned
// ERR_BAD_CALC (516) even though the TI header was intact.
QString pathWithTiSuffix(const QString &path)
{
    const QByteArray encoded = QFile::encodeName(path);
    if (tifiles_file_get_model(encoded.constData()) != CALC_NONE) {
        return path;
    }
    const QString suffix = tiSuffixFromHeader(path);
    if (suffix.isEmpty()) {
        return path;
    }
    const QString dest = path + QLatin1Char('.') + suffix;
    QFile::remove(dest);
    // Copy so an existing extensionless receive (CE2048) stays on disk.
    if (QFile::copy(path, dest)) {
        std::fprintf(stderr, "webtlp-qt[send]: using TI filename %s\n", qPrintable(dest));
        std::fflush(stderr);
        return dest;
    }
    return path;
}

} // namespace

TiBridge::TiBridge(QObject *parent)
    : QObject(parent)
    , m_native(std::make_unique<NativeState>())
{
    g_bridge = this;
    const auto env = QProcessEnvironment::systemEnvironment();
    m_forceMock = env.contains(QStringLiteral("WEBTILP_MOCK"))
#ifdef WEBTILP_FORCE_MOCK
        || true
#endif
        ;

    m_status = QStringLiteral("Idle");
    m_detail = QStringLiteral("Probe USB or start a mock session.");
    m_calcName = QStringLiteral("—");
    m_osVersion = QStringLiteral("—");
    m_deviceInfo = QStringLiteral("—");
    m_calcClock = QStringLiteral("—");
    m_backupGuide = QStringLiteral("Backup saves calculator variables. On a CE this is a .tig group.");
    m_transferFolder = defaultTransferDir();
    m_localFiles.setFolder(m_transferFolder);

    m_keyGapTimer.setSingleShot(true);
    connect(&m_keyGapTimer, &QTimer::timeout, this, &TiBridge::finishRemoteKeyGap);
    m_streamTimer.setSingleShot(true);
    connect(&m_streamTimer, &QTimer::timeout, this, &TiBridge::captureScreenFrame);

    ensureLibraries();
    refreshUsb();

    if (m_forceMock) {
        setDetail(QStringLiteral("WEBTILP_MOCK / FORCE_MOCK set — hardware path disabled."));
    }
}

TiBridge::~TiBridge()
{
    if (g_bridge == this) {
        g_bridge = nullptr;
    }
    releaseNative();
    if (m_libsReady) {
        ticalcs_library_exit();
        tifiles_library_exit();
        ticables_library_exit();
    }
}

QString TiBridge::backendSummary() const
{
    return QStringLiteral("WebTILP %1 — tilibs %2 / %3 / %4 (libusb) — GPLv2 — no WebUSB/Electron")
        .arg(QStringLiteral(WEBTILP_VERSION),
             QString::fromUtf8(ticables_version_get()),
             QString::fromUtf8(ticalcs_version_get()),
             QString::fromUtf8(tifiles_version_get()));
}

void TiBridge::setTransferFolder(const QString &folder)
{
    const QString cleaned = QDir::cleanPath(folder);
    if (cleaned.isEmpty() || cleaned == m_transferFolder) {
        return;
    }
    m_transferFolder = cleaned;
    QDir().mkpath(m_transferFolder);
    m_localFiles.setFolder(m_transferFolder);
    emit transferFolderChanged();
}

bool TiBridge::ensureLibraries()
{
    if (m_libsReady) {
        return true;
    }

    // tilibs *_library_init() return the instance count (>= 1 on success), NOT an
    // error code. Treating non-zero as failure produced a bogus red banner
    // ("ticables_library_init failed" / ERR_BUSY via ticables_error_get(1)).
    const int cablesInst = ticables_library_init();
    if (cablesInst < 1) {
        setLastError(QStringLiteral("ticables_library_init failed (instance=%1)")
                         .arg(cablesInst));
        return false;
    }
    const int filesInst = tifiles_library_init();
    if (filesInst < 1) {
        ticables_library_exit();
        setLastError(QStringLiteral("tifiles_library_init failed (instance=%1)")
                         .arg(filesInst));
        return false;
    }
    const int calcsInst = ticalcs_library_init();
    if (calcsInst < 1) {
        tifiles_library_exit();
        ticables_library_exit();
        setLastError(QStringLiteral("ticalcs_library_init failed (instance=%1)")
                         .arg(calcsInst));
        return false;
    }

    m_libsReady = true;
    setLastError({});
    return true;
}

void TiBridge::installUpdateHooks()
{
    if (!m_native || !m_native->calc) {
        return;
    }
    std::memset(&m_native->update, 0, sizeof(m_native->update));
    m_native->update.start = update_start;
    m_native->update.stop = update_stop;
    m_native->update.refresh = update_refresh;
    m_native->update.pbar = update_pbar;
    m_native->update.label = update_label;
    m_native->update.cancel = 0;
    ticalcs_update_set(m_native->calc, &m_native->update);
}

void TiBridge::reportProgressFromCallback()
{
    if (!m_native) {
        return;
    }
    const CalcUpdate &u = m_native->update;
    QString text = QString::fromUtf8(u.text);
    if (text.isEmpty()) {
        text = m_progressText;
    }
    double value = m_progress;
    if (u.max1 > 0) {
        value = static_cast<double>(u.cnt1) / static_cast<double>(u.max1);
    } else if (u.max3 > 0) {
        value = static_cast<double>(u.cnt3) / static_cast<double>(u.max3);
    }
    setProgress(value);
    setProgressText(text);
    if (m_cancelRequested) {
        m_native->update.cancel = 1;
    }
}

void TiBridge::requestCancelFromCallback()
{
    m_cancelRequested = true;
    if (m_native) {
        m_native->update.cancel = 1;
    }
}

void TiBridge::releaseNative()
{
    if (!m_native) {
        return;
    }
    if (m_native->calc) {
        ticalcs_cable_detach(m_native->calc);
        ticalcs_handle_del(m_native->calc);
        m_native->calc = nullptr;
    }
    if (m_native->cable) {
        // cable_close is safe if never opened; avoid passing NULL into tilibs.
        ticables_cable_close(m_native->cable);
        ticables_handle_del(m_native->cable);
        m_native->cable = nullptr;
    }
}

void TiBridge::refreshUsb()
{
    if (m_forceMock || !ensureLibraries()) {
        setUsbAvailable(false);
        return;
    }

    const TiUsbScan scan = scanTiUsbDevices();

    int *devices = nullptr;
    int len = 0;
    const int err = ticables_get_usb_devices(&devices, &len);

    if (scan.tiVisible == 0) {
        setUsbAvailable(false);
        setLastError({});
        setDetail(usbHintWhenMissing());
        if (devices) {
            ticables_free_usb_devices(devices);
        }
        return;
    }

    // TI VID is on the bus — distinguish permission / busy from ticables open failures.
    if (scan.accessDenied > 0 && scan.openOk == 0) {
        setUsbAvailable(false);
        setLastError(QStringLiteral(
            "TI USB device present but permission denied. Install udev/69-webtlp-qt.rules, "
            "udevadm reload+trigger, unplug/replug (you are probing as a non-root user)."));
        setDetail(scan.lines.join(QLatin1Char('\n')));
        if (devices) {
            ticables_free_usb_devices(devices);
        }
        return;
    }
    if (scan.busy > 0 && scan.openOk == 0) {
        setUsbAvailable(false);
        setLastError(QStringLiteral(
            "TI USB device busy — close Chrome WebTILP / other tilp apps, then Probe again."));
        setDetail(scan.lines.join(QLatin1Char('\n')));
        if (devices) {
            ticables_free_usb_devices(devices);
        }
        return;
    }

    if (err) {
        setUsbAvailable(false);
        setLastError(QStringLiteral("USB probe: %1").arg(tiError(err, 0)));
        setDetail(scan.lines.isEmpty()
                      ? QStringLiteral("libticables could not open the TI device.")
                      : scan.lines.join(QLatin1Char('\n')));
        if (devices) {
            ticables_free_usb_devices(devices);
        }
        return;
    }

    setUsbAvailable(len > 0);
    if (len > 0) {
        setLastError({});
        setDetail(QStringLiteral("%1 TI USB device(s) via libticables.\n%2")
                      .arg(len)
                      .arg(scan.lines.join(QLatin1Char('\n'))));
    } else {
        setDetail(QStringLiteral("TI VID seen by libusb but libticables listed 0 devices.\n%1")
                      .arg(scan.lines.join(QLatin1Char('\n'))));
    }
    ticables_free_usb_devices(devices);
}

void TiBridge::connectCalculator()
{
    if (m_busy) {
        return;
    }
    setBusy(true);
    resetProgress();
    setLastError({});

    if (m_forceMock) {
        connectMock(QStringLiteral("Forced mock mode."));
        setBusy(false);
        return;
    }

    if (!ensureLibraries()) {
        connectMock(QStringLiteral("tilibs init failed — falling back to mock."));
        setBusy(false);
        return;
    }

    refreshUsb();
    if (!m_usbAvailable) {
        // No TI on the bus — mock is a deliberate dry-run, not a silent fallback.
        connectMock(QStringLiteral("No USB device — dry-run mock session."));
        setBusy(false);
        return;
    }

    // USB is visible: never auto-mock on open failure (that hid Resource busy).
    if (!connectNative() && !m_connected) {
        setStatus(QStringLiteral("USB seen — not connected"));
        setDetail(
            QStringLiteral("%1\nClick Connect to retry after unplug/replug. "
                           "Use Mock only for a dry-run without hardware.")
                .arg(m_lastError.isEmpty() ? QStringLiteral("Native open failed.") : m_lastError));
    }

    setBusy(false);
}

bool TiBridge::connectNative()
{
    releaseNative();
    setMockMode(false);
    m_files.clear();

    // Avoid ticables_probing_do (DBUS paths log get_model/port(NULL)).
    // Descriptor scan only — no extra libusb_open, no USB reset.
    const QString prep = prepareTiUsbDevice();
    std::fprintf(stderr, "webtlp-qt[usb]: %s\n", qPrintable(prep));
    std::fflush(stderr);

    // Model from USB descriptors / product string. This enumerates and may
    // briefly open for the product string, but it does not claim iface 0.
    // Claiming for probe, then releasing, then claiming again in attach left
    // CE bulk IN silent (slv_bulk_read timeout / error 4) even though the
    // second claim succeeded.
    CalcModel model = CALC_NONE;
    CableDeviceInfo *devInfos = nullptr;
    int nInfos = 0;
    int err = ticables_get_usb_device_info(&devInfos, &nInfos);
    if (!err && nInfos > 0 && devInfos) {
        model = ticalcs_device_info_to_model(&devInfos[0]);
        std::fprintf(stderr,
                     "webtlp-qt[usb]: device_info family=%d variant=%d model=%s\n",
                     static_cast<int>(devInfos[0].family),
                     static_cast<int>(devInfos[0].variant),
                     ticalcs_model_to_string(model));
        std::fflush(stderr);
    }
    if (devInfos) {
        ticables_free_usb_device_info(devInfos);
        devInfos = nullptr;
    }

    int *list = nullptr;
    int n = 0;
    err = ticables_get_usb_devices(&list, &n);
    if (err || n <= 0) {
        setLastError(QStringLiteral("No TI USB PID listed by libticables (%1)\n%2")
                         .arg(err ? tiError(err, 0) : QStringLiteral("n=0"), prep));
        if (list) {
            ticables_free_usb_devices(list);
        }
        return false;
    }
    const CablePort port = PORT_1;
    const int firstPid = list[0];
    ticables_free_usb_devices(list);
    list = nullptr;

    if (model == CALC_NONE) {
        // 0451:e008 is shared by TI-84+ SE and TI-84 Plus CE. Mapping CE to
        // CALC_TI84P_USB would speak the 84+ DUSB dialect and bulk IN times out.
        if (firstPid == PID_TI84P_SE) {
            model = CALC_TI84PCE_USB;
        } else if (firstPid == PID_TI84P) {
            model = CALC_TI84P_USB;
        } else if (firstPid == PID_TI89TM) {
            model = CALC_TI89T_USB;
        } else if (firstPid == PID_NSPIRE) {
            model = CALC_NSPIRE;
        }
        std::fprintf(stderr, "webtlp-qt[usb]: PID fallback model=%s pid=0x%04x\n",
                     ticalcs_model_to_string(model), firstPid);
        std::fflush(stderr);
    }
    if (model == CALC_NONE) {
        setLastError(QStringLiteral("Could not map USB PID 0x%1 to a calc model.\n%2")
                         .arg(firstPid, 4, 16, QLatin1Char('0'))
                         .arg(prep));
        return false;
    }
    m_calcModel = static_cast<int>(model);

    m_native->cable = ticables_handle_new(CABLE_USB, port);
    if (!m_native->cable) {
        setLastError(QStringLiteral("ticables_handle_new(CABLE_USB) failed"));
        return false;
    }
    // Timeout stored even before open (API returns -1). 50 = 5.0s for CE.
    (void)ticables_options_set_timeout(m_native->cable, 50);

    m_native->calc = ticalcs_handle_new(model);
    if (!m_native->calc) {
        setLastError(QStringLiteral("ticalcs_handle_new failed"));
        releaseNative();
        return false;
    }

    // ticalcs_cable_attach() is the only claim of iface 0.
    std::fprintf(stderr, "webtlp-qt[usb]: attach-only open (no probe claim)\n");
    std::fflush(stderr);
    err = ticalcs_cable_attach(m_native->calc, m_native->cable);
    if (err) {
        const QString detail = (err < 256) ? tiError(err, 0) : tiError(err, 1);
        setLastError(QStringLiteral("cable_attach: %1 (pid=0x%2)\n%3")
                         .arg(detail)
                         .arg(firstPid, 4, 16, QLatin1Char('0'))
                         .arg(prep));
        releaseNative();
        return false;
    }
    (void)ticables_options_set_timeout(m_native->cable, 50);
    std::fprintf(stderr, "webtlp-qt[usb]: cable timeout=%u (x100 ms)\n",
                 ticables_get_timeout(m_native->cable));
    std::fflush(stderr);
    installUpdateHooks();

    // CE DUSB starts with buffer-size negotiation + mode set. Skipping that
    // and going straight to get_version leaves bulk IN silent (error 4).
    err = ticalcs_calc_isready(m_native->calc);
    if (err) {
        std::fprintf(stderr, "webtlp-qt[usb]: is_ready failed: %s\n",
                     qPrintable(tiError(err, 1)));
        std::fflush(stderr);
        setLastError(QStringLiteral("is_ready: %1").arg(tiError(err, 1)));
        releaseNative();
        setConnected(false);
        return false;
    }
    std::fprintf(stderr, "webtlp-qt[usb]: is_ready ok\n");
    std::fflush(stderr);

    CalcInfos infos{};
    err = ticalcs_calc_get_version(m_native->calc, &infos);
    if (!err) {
        setOsVersion(QString::fromUtf8(infos.os_version));
        if (infos.product_name[0]) {
            setCalcName(QString::fromUtf8(infos.product_name));
        } else {
            setCalcName(QString::fromUtf8(ticalcs_model_to_string(model)));
        }
        if (infos.model != CALC_NONE) {
            m_calcModel = static_cast<int>(infos.model);
        }
    } else {
        setCalcName(QString::fromUtf8(ticalcs_model_to_string(model)));
        setOsVersion(QStringLiteral("unknown"));
        setLastError(QStringLiteral("get_version: %1").arg(tiError(err, 1)));
    }

    setConnected(true);
    setNeedsReconnect(false);
    setStatus(QStringLiteral("Connected"));
    setDetail(QStringLiteral("Native USB via libticables / libticalcs."));
    if (!err) {
        setLastError({});
    }
    refreshDeviceInfoNative();
    refreshCapabilityFlags();
    refreshDirectoryNative();
    return m_lastError.isEmpty();
}

void TiBridge::connectMock(const QString &reason)
{
    releaseNative();
    setMockMode(true);
    m_calcModel = static_cast<int>(CALC_TI84PCE_USB);
    setCalcName(QStringLiteral("TI-84 Plus CE (mock)"));
    setOsVersion(QStringLiteral("5.8.0"));
    setDeviceInfo(QStringLiteral(
        "Product: TI-84 Plus CE (mock)\n"
        "Model: TI84+CE\n"
        "OS: 5.8.0\n"
        "Boot: 5.0.0.0089\n"
        "LCD: 320×240, 16 bpp\n"
        "RAM free: 154.0 KiB\n"
        "Flash free: 3.1 MiB\n"
        "Battery: OK"));
    setCalcClock(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    setBackupGuide(QStringLiteral(
        "Mock CE backup writes calculator_backup.tig. Classic TI-82/83/85/86 backups need the calculator LINK menu."));
    setSupportsFolders(false);
    setSupportsOsSend(false);
    setSupportsOsReceive(false);
    m_files.loadMockSample();
    setConnected(true);
    setNeedsReconnect(false);
    setStatus(QStringLiteral("Mock connected"));
    setDetail(reason);
    setLastError({});
}

void TiBridge::disconnectCalculator()
{
    if (m_busy) {
        cancelTransfer();
    }
    clearRemoteKeyQueue();
    stopScreenStream();
    m_screenFrame = QImage();
    emit screenFrameChanged();
    releaseNative();
    m_files.clear();
    setConnected(false);
    setMockMode(false);
    setCalcName(QStringLiteral("—"));
    setOsVersion(QStringLiteral("—"));
    setDeviceInfo(QStringLiteral("—"));
    setCalcClock(QStringLiteral("—"));
    setBackupGuide({});
    setSupportsFolders(false);
    setSupportsOsSend(false);
    setSupportsOsReceive(false);
    setNeedsReconnect(false);
    setStatus(QStringLiteral("Disconnected"));
    setDetail(QStringLiteral("Cable closed. Ready to probe again."));
    resetProgress();
    refreshUsb();
}

void TiBridge::refreshDirectory()
{
    if (!m_connected || m_busy) {
        return;
    }
    setBusy(true);
    resetProgress();
    setProgressText(QStringLiteral("Refreshing directory…"));
    if (m_mockMode) {
        m_files.loadMockSample();
        setDetail(QStringLiteral("Mock directory refreshed."));
        setLastError({});
    } else if (!refreshDirectoryNative()) {
        setDetail(QStringLiteral("Directory refresh failed."));
        recoverCableAfterFailure();
    }
    resetProgress();
    setBusy(false);
}

bool TiBridge::refreshDirectoryNative()
{
    if (!m_native || !m_native->calc) {
        return false;
    }

    GNode *vars = nullptr;
    GNode *apps = nullptr;
    const int err = ticalcs_calc_get_dirlist(m_native->calc, &vars, &apps);
    if (err) {
        setLastError(QStringLiteral("dirlist: %1").arg(tiError(err, 1)));
        return false;
    }

    m_files.setEntries(flattenDirlist(vars, apps, static_cast<CalcModel>(m_calcModel)));
    ticalcs_dirlist_destroy(&vars);
    ticalcs_dirlist_destroy(&apps);
    setDetail(QStringLiteral("%1 items on calculator.").arg(m_files.rowCount()));
    setLastError({});
    // Leave the last "Parsing <varname>" label only while the list is loading.
    if (m_progressText.startsWith(QStringLiteral("Parsing "))) {
        setProgressText({});
    }
    return true;
}

void TiBridge::enableMockPreview()
{
    if (m_busy) {
        return;
    }
    connectMock(QStringLiteral("Manual mock preview (no hardware)."));
}

void TiBridge::sendSelectedLocalFile()
{
    // UI should call sendLocalPath with an explicit path; keep slot for convenience bindings.
    setLastError(QStringLiteral("Select a TI file on the computer pane, then Send →."));
}

void TiBridge::sendLocalPath(const QString &path)
{
    if (!m_connected || m_busy || path.isEmpty()) {
        return;
    }
    if (localPathIsOs(path) && !m_supportsOsSend) {
        setLastError(QStringLiteral("OS send is not supported on this calculator."));
        return;
    }
    const QFileInfo info(path);
    if (!info.exists() || info.isDir()) {
        setLastError(QStringLiteral("Choose a TI file on the computer pane."));
        return;
    }

    const QString sendPath = pathWithTiSuffix(path);
    const QFileInfo sendInfo(sendPath);

    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Sending %1…").arg(sendInfo.fileName()));
    setStatus(QStringLiteral("Sending"));
    setLastError({});

    bool ok = false;
    if (m_mockMode) {
        ok = sendMock(sendPath);
    } else {
        ok = sendNative(sendPath);
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setDetail(QStringLiteral("Sent %1.").arg(sendInfo.fileName()));
        setProgress(1.0);
        setProgressText(QStringLiteral("Send complete"));
        emit transferFinished(true, QStringLiteral("Sent %1").arg(sendInfo.fileName()));
        if (!m_mockMode) {
            // Dirlist callbacks write labels like "Parsing Français". Those are
            // not send status. Refresh, then restore the send result.
            setProgressText(QStringLiteral("Refreshing directory…"));
            refreshDirectoryNative();
            setProgress(1.0);
            setProgressText(QStringLiteral("Send complete"));
            setDetail(QStringLiteral("Sent %1.").arg(sendInfo.fileName()));
        }
        m_localFiles.refresh();
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("Send failed"));
        m_localFiles.refresh();
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }

    setBusy(false);
}

bool TiBridge::sendNative(const QString &path)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    installUpdateHooks();
    m_native->update.cancel = 0;

    const QByteArray pathBytes = QFile::encodeName(path);
    int err = 0;
    const bool longTransfer = tifiles_file_is_os(pathBytes.constData())
        || tifiles_file_is_tigroup(pathBytes.constData())
        || tifiles_file_is_backup(pathBytes.constData());
    if (longTransfer) {
        setCableTimeout(300);
    }
    if (tifiles_file_is_tigroup(pathBytes.constData())) {
        err = ticalcs_calc_send_tigroup2(m_native->calc, pathBytes.constData(), TIG_ALL);
    } else if (tifiles_file_is_backup(pathBytes.constData())) {
        const CalcFeatures features = ticalcs_calc_features(m_native->calc);
        if (!(features & FTS_BACKUP)) {
            setCableTimeout(50);
            setLastError(QStringLiteral(
                "This calculator restores from a .tig group backup, not a classic backup file."));
            return false;
        }
        err = ticalcs_calc_send_backup2(m_native->calc, pathBytes.constData());
    } else if (tifiles_file_is_app(pathBytes.constData())) {
        err = ticalcs_calc_send_app2(m_native->calc, pathBytes.constData());
    } else if (tifiles_file_is_flash(pathBytes.constData()) && tifiles_file_is_os(pathBytes.constData())) {
        err = ticalcs_calc_send_os2(m_native->calc, pathBytes.constData());
    } else if (tifiles_file_is_regular(pathBytes.constData()) || tifiles_file_is_group(pathBytes.constData())
               || tifiles_file_is_ti(pathBytes.constData())) {
        err = ticalcs_calc_send_var2(m_native->calc, MODE_NORMAL, pathBytes.constData());
    } else {
        setCableTimeout(50);
        setLastError(QStringLiteral("Not a recognized TI variable/app file."));
        return false;
    }
    if (longTransfer) {
        setCableTimeout(50);
    }

    if (err) {
        // ticalcs passes tifiles codes through. 516 is tifiles ERR_BAD_CALC,
        // which ticalcs_error_get does not know, so decode by range.
        const int side = (err >= 512) ? 2 : 1;
        setLastError(QStringLiteral("send: %1").arg(tiError(err, side)));
        return false;
    }
    return true;
}

bool TiBridge::sendMock(const QString &path)
{
    const QFileInfo info(path);
    for (int i = 0; i < 8; ++i) {
        if (m_cancelRequested) {
            setLastError(QStringLiteral("Send cancelled."));
            return false;
        }
        setProgress((i + 1) / 8.0);
        setProgressText(QStringLiteral("Mock send %1%").arg((i + 1) * 12));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }

    CalcFileEntry entry;
    entry.name = info.completeBaseName().left(8).toUpper();
    entry.type = info.suffix().toUpper();
    entry.typeId = 0x06;
    entry.folder = QStringLiteral("main");
    entry.size = info.size();
    entry.isApp = info.suffix().compare(QStringLiteral("8xk"), Qt::CaseInsensitive) == 0
        || info.suffix().compare(QStringLiteral("8ck"), Qt::CaseInsensitive) == 0;
    m_files.upsertMock(entry);
    return true;
}

void TiBridge::receiveSelectedCalcFile()
{
    if (!m_connected || m_busy || !m_files.hasSelection()) {
        setLastError(QStringLiteral("Select a variable or app on the calculator pane."));
        return;
    }

    const QVector<CalcFileEntry> entries = m_files.selectedEntries();
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setStatus(QStringLiteral("Receiving"));
    setLastError({});

    QString outPath;
    QString lastName;
    bool ok = true;
    int done = 0;
    for (const CalcFileEntry &entry : entries) {
        if (m_cancelRequested) {
            setLastError(QStringLiteral("Receive cancelled."));
            ok = false;
            break;
        }
        setProgressText(QStringLiteral("Receiving %1…").arg(entry.name));
        QString onePath;
        const bool oneOk = m_mockMode ? receiveMock(entry, &onePath) : receiveNative(entry, &onePath);
        if (!oneOk) {
            ok = false;
            break;
        }
        outPath = onePath;
        lastName = entry.name;
        ++done;
        setProgress(static_cast<double>(done) / static_cast<double>(entries.size()));
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setDetail(entries.size() == 1
                      ? QStringLiteral("Saved %1").arg(outPath)
                      : QStringLiteral("Saved %1 calculator items.").arg(entries.size()));
        setProgress(1.0);
        setProgressText(QStringLiteral("Receive complete"));
        if (m_lastReceivedPath != outPath) {
            m_lastReceivedPath = outPath;
            emit lastReceivedPathChanged();
        }
        m_localFiles.setFolder(QFileInfo(outPath).absolutePath());
        m_localFiles.refresh();
        emit transferFinished(true, entries.size() == 1
                                        ? QStringLiteral("Received %1").arg(lastName)
                                        : QStringLiteral("Received %1 items").arg(entries.size()));
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("Receive failed"));
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::receiveNative(const CalcFileEntry &entry, QString *outPath)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    installUpdateHooks();
    m_native->update.cancel = 0;

    VarRequest req{};
    std::strncpy(req.name, entry.name.toUtf8().constData(), sizeof(req.name) - 1);
    std::strncpy(req.folder, entry.folder.toUtf8().constData(), sizeof(req.folder) - 1);
    req.type = entry.typeId;
    req.size = static_cast<uint32_t>(entry.size);

    QDir().mkpath(m_transferFolder);
    const QString suggested = QDir(m_transferFolder).filePath(entry.name);
    const QByteArray pathBytes = QFile::encodeName(suggested);

    int err = 0;
    if (entry.isApp) {
        err = ticalcs_calc_recv_app2(m_native->calc, pathBytes.constData(), &req);
    } else {
        err = ticalcs_calc_recv_var2(m_native->calc, MODE_NORMAL, pathBytes.constData(), &req);
    }
    if (err) {
        setLastError(QStringLiteral("recv: %1").arg(tiError(err, 1)));
        return false;
    }

    // tifiles writes the path we pass. Give the file a TI suffix so Send can
    // treat it like any other local program (CE receive used to save "CE2048").
    QString finalPath = suggested;
    const QDir dir(m_transferFolder);
    const auto matches = dir.entryList(QStringList{entry.name + QLatin1Char('*')}, QDir::Files, QDir::Time);
    if (!matches.isEmpty()) {
        finalPath = dir.filePath(matches.first());
    }

    const QFileInfo saved(finalPath);
    if (saved.suffix().isEmpty()) {
        const CalcModel model = static_cast<CalcModel>(m_calcModel);
        const char *ext = entry.isApp ? tifiles_fext_of_flash_app(model)
                                      : tifiles_vartype2fext(model, entry.typeId);
        QString suffix = QString::fromUtf8(ext ? ext : "");
        if (suffix.isEmpty()) {
            suffix = entry.isApp ? QStringLiteral("8xk") : QStringLiteral("8xp");
        }
        const QString renamed = finalPath + QLatin1Char('.') + suffix;
        QFile::remove(renamed);
        if (QFile::rename(finalPath, renamed)) {
            finalPath = renamed;
        }
    }
    if (outPath) {
        *outPath = finalPath;
    }
    return true;
}

bool TiBridge::receiveMock(const CalcFileEntry &entry, QString *outPath)
{
    for (int i = 0; i < 8; ++i) {
        if (m_cancelRequested) {
            setLastError(QStringLiteral("Receive cancelled."));
            return false;
        }
        setProgress((i + 1) / 8.0);
        setProgressText(QStringLiteral("Mock receive %1%").arg((i + 1) * 12));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }

    QDir().mkpath(m_transferFolder);
    const QString ext = entry.isApp ? QStringLiteral("8xk") : QStringLiteral("8xp");
    const QString path = QDir(m_transferFolder).filePath(entry.name + QLatin1Char('.') + ext);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setLastError(QStringLiteral("Cannot write %1").arg(path));
        return false;
    }
    const QByteArray payload = QStringLiteral("WebTILP mock receive of %1 (%2), %3 bytes\n")
                                   .arg(entry.name, entry.type)
                                   .arg(entry.size)
                                   .toUtf8();
    file.write(payload);
    file.close();
    if (outPath) {
        *outPath = path;
    }
    return true;
}

void TiBridge::cancelTransfer()
{
    m_cancelRequested = true;
    if (m_native) {
        m_native->update.cancel = 1;
    }
    setProgressText(QStringLiteral("Cancel requested…"));
}

void TiBridge::takeScreenshot()
{
    if (!m_connected || m_busy) {
        return;
    }
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Capturing screen…"));
    setStatus(QStringLiteral("Screenshot"));
    setLastError({});

    QString outPath;
    bool ok = false;
    if (m_mockMode) {
        QDir().mkpath(m_transferFolder);
        outPath = QDir(m_transferFolder).filePath(
            QStringLiteral("screenshot-mock-%1.ppm")
                .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-hhmmss"))));
        QFile file(outPath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write("P3\n2 2\n255\n0 0 0  91 210 195\n90 140 255  232 237 245\n");
            file.close();
            ok = true;
            setProgress(1.0);
        } else {
            setLastError(QStringLiteral("Cannot write mock screenshot."));
        }
    } else {
        ok = screenshotNative(&outPath);
    }

    if (ok) {
        setDetail(QStringLiteral("Screenshot saved: %1").arg(outPath));
        m_localFiles.refresh();
        emit transferFinished(true, QStringLiteral("Screenshot saved"));
    } else {
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
    setBusy(false);
}

void TiBridge::setScreenStreaming(bool streaming)
{
    if (m_screenStreaming == streaming) {
        return;
    }
    m_screenStreaming = streaming;
    emit screenStreamingChanged();
}

void TiBridge::publishScreenFrame(const QImage &frame)
{
    m_screenFrame = frame;
    ++m_screenFrameId;
    emit screenFrameChanged();
}

void TiBridge::startScreenStream()
{
    if (!m_connected) {
        setLastError(QStringLiteral("Connect a calculator before starting the screen preview."));
        return;
    }
    if (m_screenStreaming) {
        return;
    }
    setLastError({});
    m_streamGapArmed = false;
    setScreenStreaming(true);
    setDetail(QStringLiteral("Screen preview started. The next capture waits at least 4 seconds after the previous frame finishes."));
    scheduleScreenFrame();
}

void TiBridge::stopScreenStream()
{
    m_streamTimer.stop();
    if (!m_screenStreaming) {
        return;
    }
    setScreenStreaming(false);
    if (m_connected) {
        setDetail(QStringLiteral("Screen preview stopped. The calculator stays connected."));
    }
}

bool TiBridge::screenCaptureBlocked() const
{
    return m_busy || m_frameBusy || m_keySending || m_keyGapActive || !m_pendingKeys.isEmpty();
}

int TiBridge::streamDelayMs() const
{
    // Neil said 0.1.18 still slowed the CE. Wait 4 s after a frame finishes,
    // and 1 s after the last key, so the calculator can take keys in between.
    // The first frame can start at once. These gaps are not a measured rate.
    int delayMs = 0;
    if (m_streamGapArmed) {
        const qint64 elapsed = m_streamClock.elapsed();
        if (elapsed < 4000) {
            delayMs = static_cast<int>(4000 - elapsed);
        }
    }
    if (m_keyQuietArmed) {
        const qint64 sinceKey = m_keyClock.elapsed();
        if (sinceKey < 1000) {
            delayMs = qMax(delayMs, static_cast<int>(1000 - sinceKey));
        }
    }
    return delayMs;
}

void TiBridge::scheduleScreenFrame()
{
    if (!m_screenStreaming || !m_connected || m_frameBusy) {
        return;
    }
    // Do not start a capture while a key is pending, sending, or in its gap.
    if (screenCaptureBlocked()) {
        m_streamTimer.start(40);
        return;
    }
    m_streamTimer.start(streamDelayMs());
}

void TiBridge::captureScreenFrame()
{
    // A timer that fired during the capture's processEvents must not start
    // a second capture. The in-flight capture reschedules when it finishes.
    if (m_frameBusy) {
        return;
    }
    if (!m_screenStreaming || !m_connected) {
        return;
    }
    m_streamTimer.stop();
    if (screenCaptureBlocked()) {
        scheduleScreenFrame();
        return;
    }
    if (streamDelayMs() > 0) {
        scheduleScreenFrame();
        return;
    }

    m_frameBusy = true;
    QImage frame;
    bool ok = false;
    if (m_mockMode) {
        frame = QImage(320, 240, QImage::Format_RGB888);
        frame.fill(QColor(0x15, 0x20, 0x28));
        const int bar = (m_screenFrameId * 8) % 300;
        for (int y = 40; y < 56; ++y) {
            for (int x = bar; x < bar + 20 && x < 320; ++x) {
                frame.setPixel(x, y, qRgb(91, 210, 195));
            }
        }
        ok = true;
    } else {
        ok = captureScreenImage(&frame);
    }
    m_frameBusy = false;
    m_streamGapArmed = true;
    m_streamClock.restart();

    if (!ok) {
        const QString error = m_lastError;
        stopScreenStream();
        if (!error.isEmpty()) {
            setLastError(error);
        }
        // Stop first. Reattach only if the failed frame left the link unusable.
        // This path does not USB-reset the calculator.
        if (!m_mockMode) {
            recoverCableAfterFailure();
        }
        return;
    }

    if (!m_screenStreaming || !m_connected) {
        return;
    }
    publishScreenFrame(frame);
    if (!m_pendingKeys.isEmpty() && !m_keySending && !m_keyGapActive && !m_busy) {
        dispatchNextQueuedKey();
        return;
    }
    scheduleScreenFrame();
}

bool TiBridge::captureScreenImage(QImage *image)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    installUpdateHooks();

    // Native CE/CSE frames are 320x240 RGB565 LE; 84+ is 96x64 mono.
    // recv_screen returns that native buffer. Dumping it as P6 RGB888 tiled
    // the image and left a black lower half.
    CalcScreenCoord sc{};
    uint8_t *native = nullptr;
    int err = ticalcs_calc_recv_screen(m_native->calc, &sc, &native);
    if (err || !native) {
        setLastError(QStringLiteral("screenshot: %1").arg(err ? tiError(err, 1) : QStringLiteral("null bitmap")));
        return false;
    }

    const unsigned int w = sc.width;
    const unsigned int h = sc.height;
    if (!m_screenStreaming) {
        std::fprintf(stderr, "webtlp-qt[usb]: screenshot %ux%u pixfmt=%d clipped=%ux%u\n",
                     w, h, static_cast<int>(sc.pixel_format),
                     sc.clipped_width, sc.clipped_height);
        std::fflush(stderr);
    }
    if (w == 0 || h == 0 || w > 320 || h > 240) {
        ticalcs_free_screen(native);
        setLastError(QStringLiteral("screenshot: unexpected size %1x%2").arg(w).arg(h));
        return false;
    }

    QByteArray rgb(static_cast<int>(3u * w * h), Qt::Uninitialized);
    err = ticalcs_screen_convert_native_to_rgb888(
        sc.pixel_format, native, w, h, reinterpret_cast<uint8_t *>(rgb.data()));
    ticalcs_free_screen(native);
    native = nullptr;
    if (err) {
        setLastError(QStringLiteral("screenshot convert: %1").arg(tiError(err, 1)));
        return false;
    }

    QImage frame(reinterpret_cast<const uchar *>(rgb.constData()),
                 static_cast<int>(w), static_cast<int>(h),
                 static_cast<int>(w * 3), QImage::Format_RGB888);
    if (image) {
        *image = frame.copy();
    }
    return true;
}

bool TiBridge::screenshotNative(QString *outPath)
{
    QImage frame;
    if (!captureScreenImage(&frame)) {
        return false;
    }
    const int w = frame.width();
    const int h = frame.height();

    QDir().mkpath(m_transferFolder);
    const QString path = QDir(m_transferFolder).filePath(
        QStringLiteral("screenshot-%1.ppm")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-hhmmss"))));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setLastError(QStringLiteral("Cannot write %1").arg(path));
        return false;
    }

    const QByteArray header = QStringLiteral("P6\n%1 %2\n255\n").arg(w).arg(h).toUtf8();
    if (file.write(header) != header.size()) {
        file.close();
        setLastError(QStringLiteral("Cannot write %1").arg(path));
        return false;
    }
    for (int y = 0; y < h; ++y) {
        const char *row = reinterpret_cast<const char *>(frame.constScanLine(y));
        if (file.write(row, w * 3) != w * 3) {
            file.close();
            setLastError(QStringLiteral("Cannot write %1").arg(path));
            return false;
        }
    }
    file.close();

    if (outPath) {
        *outPath = path;
    }
    setProgress(1.0);
    setProgressText(QStringLiteral("Screenshot complete"));
    return true;
}

QString TiBridge::selectedCalcLabel() const
{
    if (!m_files.hasSelection()) {
        return {};
    }
    if (m_files.selectedCount() > 1) {
        return QStringLiteral("%1 selected items").arg(m_files.selectedCount());
    }
    const CalcFileEntry entry = m_files.selectedEntry();
    const QString kind = entry.isApp ? QStringLiteral("app") : entry.type;
    return QStringLiteral("%1 (%2)").arg(entry.name, kind);
}

bool TiBridge::localPathIsOs(const QString &path) const
{
    if (path.isEmpty()) {
        return false;
    }
    const QByteArray encoded = QFile::encodeName(path);
    if (m_libsReady && tifiles_file_is_os(encoded.constData())) {
        return true;
    }
    const QString lower = QFileInfo(path).fileName().toLower();
    return lower.endsWith(QLatin1String(".8xu")) || lower.endsWith(QLatin1String(".8eu"));
}

bool TiBridge::localPathIsBackup(const QString &path) const
{
    if (path.isEmpty()) {
        return false;
    }
    const QByteArray encoded = QFile::encodeName(path);
    if (m_libsReady
        && (tifiles_file_is_backup(encoded.constData()) || tifiles_file_is_tigroup(encoded.constData()))) {
        return true;
    }
    const QString lower = QFileInfo(path).fileName().toLower();
    return lower.endsWith(QLatin1String(".tig")) || lower.endsWith(QLatin1String(".8xb"))
        || lower.endsWith(QLatin1String(".b84")) || lower.endsWith(QLatin1String(".b83"));
}

void TiBridge::setCableTimeout(int units)
{
    if (m_native && m_native->cable) {
        (void)ticables_options_set_timeout(m_native->cable, units);
    }
}

void TiBridge::recoverCableAfterFailure()
{
    if (m_mockMode || m_recovering || m_cancelRequested || !m_connected) {
        if (!m_mockMode && !m_cancelRequested) {
            setNeedsReconnect(true);
        }
        return;
    }
    m_recovering = true;
    const QString savedError = m_lastError;
    std::fprintf(stderr, "webtlp-qt[usb]: reconnecting cable after failed transfer (no USB reset)\n");
    std::fflush(stderr);
    setProgressText(QStringLiteral("Reconnecting cable…"));
    setConnected(false);
    const bool reopened = connectNative();
    m_recovering = false;
    if (!savedError.isEmpty()) {
        setLastError(savedError);
    }
    if (reopened && m_connected) {
        setNeedsReconnect(false);
        setDetail(QStringLiteral("%1\nCable reconnected. Retry the transfer.")
                      .arg(savedError.isEmpty() ? QStringLiteral("Transfer failed.") : savedError));
    } else {
        setNeedsReconnect(true);
        setStatus(QStringLiteral("USB seen — not connected"));
        setDetail(QStringLiteral("%1\nCable reconnect failed. Click Reconnect or unplug/replug.")
                      .arg(savedError.isEmpty() ? QStringLiteral("Transfer failed.") : savedError));
    }
}

void TiBridge::reconnectCalculator()
{
    if (m_busy) {
        return;
    }
    setBusy(true);
    resetProgress();
    setLastError({});
    setProgressText(QStringLiteral("Reconnecting cable…"));
    setStatus(QStringLiteral("Reconnecting"));

    if (m_mockMode || m_forceMock) {
        connectMock(QStringLiteral("Mock cable reconnected."));
        setProgressText(QStringLiteral("Reconnect complete"));
        setBusy(false);
        return;
    }

    if (!ensureLibraries()) {
        setLastError(QStringLiteral("tilibs init failed; cannot reconnect."));
        setBusy(false);
        return;
    }

    // Software close + attach only. USB bus reset re-enumerates the CE and
    // previously broke claim/dirlist, so reconnect never calls libusb_reset.
    releaseNative();
    setConnected(false);
    refreshUsb();
    if (!m_usbAvailable) {
        setStatus(QStringLiteral("Disconnected"));
        setDetail(usbHintWhenMissing());
        setNeedsReconnect(true);
        setBusy(false);
        return;
    }
    if (connectNative() && m_connected) {
        setProgress(1.0);
        setProgressText(QStringLiteral("Reconnect complete"));
        setDetail(QStringLiteral("Cable reconnected. Native USB via libticables / libticalcs."));
    } else if (!m_connected) {
        setStatus(QStringLiteral("USB seen — not connected"));
        setNeedsReconnect(true);
    }
    setBusy(false);
}

void TiBridge::refreshDeviceInfo()
{
    if (!m_connected || m_busy) {
        return;
    }
    setBusy(true);
    resetProgress();
    setProgressText(QStringLiteral("Reading device info…"));
    if (m_mockMode) {
        setCalcClock(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
        setDetail(m_deviceInfo);
        setLastError({});
        setProgress(1.0);
        setProgressText(QStringLiteral("Device info ready"));
    } else if (refreshDeviceInfoNative()) {
        setProgress(1.0);
        setProgressText(QStringLiteral("Device info ready"));
    } else {
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::refreshDeviceInfoNative()
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    installUpdateHooks();

    CalcInfos infos{};
    const int err = ticalcs_calc_get_version(m_native->calc, &infos);
    if (err) {
        setLastError(QStringLiteral("device info: %1").arg(tiError(err, 1)));
        return false;
    }
    if (infos.os_version[0]) {
        setOsVersion(QString::fromUtf8(infos.os_version));
    }
    if (infos.product_name[0]) {
        setCalcName(QString::fromUtf8(infos.product_name));
    }
    if (infos.model != CALC_NONE) {
        m_calcModel = static_cast<int>(infos.model);
    }

    uint32_t ramFree = 0;
    uint32_t flashFree = 0;
    bool haveMemfree = false;
    const CalcFeatures features = ticalcs_calc_features(m_native->calc);
    if (features & FTS_MEMFREE) {
        haveMemfree = ticalcs_calc_get_memfree(m_native->calc, &ramFree, &flashFree) == 0;
    }
    setDeviceInfo(formatDeviceInfo(infos, ramFree, flashFree, haveMemfree));
    setDetail(m_deviceInfo);

    CalcClock clock{};
    if ((features & OPS_CLOCK) && ticalcs_calc_get_clock(m_native->calc, &clock) == 0) {
        setCalcClock(formatClock(clock));
    }
    setLastError({});
    return true;
}

void TiBridge::deleteSelectedCalcFile()
{
    if (!m_connected || m_busy || !m_files.hasSelection()) {
        setLastError(QStringLiteral("Select a variable or app on the calculator pane."));
        return;
    }
    const QVector<CalcFileEntry> entries = m_files.selectedEntries();
    const QString label = entries.size() == 1
                              ? entries.first().name
                              : QStringLiteral("%1 items").arg(entries.size());
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Deleting %1…").arg(label));
    setStatus(QStringLiteral("Deleting"));
    setLastError({});

    bool ok = true;
    if (m_mockMode) {
        ok = m_files.removeSelectedRows();
        if (!ok) {
            setLastError(QStringLiteral("Nothing selected to delete."));
        }
    } else {
        for (const CalcFileEntry &entry : entries) {
            if (!deleteNative(entry)) {
                ok = false;
                break;
            }
        }
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setDetail(QStringLiteral("Deleted %1.").arg(label));
        setProgress(1.0);
        setProgressText(QStringLiteral("Delete complete"));
        emit transferFinished(true, QStringLiteral("Deleted %1").arg(label));
        if (!m_mockMode) {
            refreshDirectoryNative();
            setProgress(1.0);
            setProgressText(QStringLiteral("Delete complete"));
            setDetail(QStringLiteral("Deleted %1.").arg(label));
        }
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("Delete failed"));
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::deleteNative(const CalcFileEntry &entry)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    const CalcFeatures features = ticalcs_calc_features(m_native->calc);
    if (!(features & OPS_DELVAR)) {
        setLastError(QStringLiteral("This calculator does not support deleting variables over USB."));
        return false;
    }
    installUpdateHooks();
    m_native->update.cancel = 0;

    VarRequest req{};
    std::strncpy(req.name, entry.name.toUtf8().constData(), sizeof(req.name) - 1);
    std::strncpy(req.folder, entry.folder.toUtf8().constData(), sizeof(req.folder) - 1);
    req.type = entry.typeId;
    req.size = static_cast<uint32_t>(entry.size);

    const int err = ticalcs_calc_del_var(m_native->calc, &req);
    if (err) {
        setLastError(QStringLiteral("delete: %1").arg(tiError(err, 1)));
        return false;
    }
    return true;
}

void TiBridge::receiveBackup()
{
    if (!m_connected || m_busy) {
        return;
    }
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Receiving backup…"));
    setStatus(QStringLiteral("Backup"));
    setLastError({});

    QString outPath;
    bool ok = false;
    if (m_mockMode) {
        QDir().mkpath(m_transferFolder);
        outPath = QDir(m_transferFolder).filePath(QStringLiteral("calculator_backup.tig"));
        QFile file(outPath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write("WebTILP mock TI group backup\n");
            file.close();
            ok = true;
        } else {
            setLastError(QStringLiteral("Cannot write mock backup."));
        }
    } else {
        ok = backupNative(&outPath);
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setDetail(QStringLiteral("Backup saved: %1").arg(outPath));
        setProgress(1.0);
        setProgressText(QStringLiteral("Backup complete"));
        if (m_lastReceivedPath != outPath) {
            m_lastReceivedPath = outPath;
            emit lastReceivedPathChanged();
        }
        m_localFiles.refresh();
        emit transferFinished(true, QStringLiteral("Backup saved"));
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("Backup failed"));
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::backupNative(QString *outPath)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    installUpdateHooks();
    m_native->update.cancel = 0;
    setCableTimeout(300);

    QDir().mkpath(m_transferFolder);
    const CalcModel model = static_cast<CalcModel>(m_calcModel);
    const CalcFeatures features = ticalcs_calc_features(m_native->calc);
    QString path;
    int err = 0;
    if (features & FTS_BACKUP) {
        const char *ext = tifiles_fext_of_backup(model);
        const QString suffix = QString::fromUtf8(ext && ext[0] ? ext : "8xb");
        path = QDir(m_transferFolder).filePath(QStringLiteral("calculator_backup.") + suffix);
        const QByteArray pathBytes = QFile::encodeName(path);
        err = ticalcs_calc_recv_backup2(m_native->calc, pathBytes.constData());
    } else {
        // CE / 83PCE advertise OPS_BACKUP but the classic backup ops are no-ops.
        // A .tig group of RAM, archive, and apps is the usable backup.
        path = QDir(m_transferFolder).filePath(QStringLiteral("calculator_backup.tig"));
        const QByteArray pathBytes = QFile::encodeName(path);
        err = ticalcs_calc_recv_tigroup2(m_native->calc, pathBytes.constData(), TIG_ALL);
    }
    setCableTimeout(50);
    if (err) {
        const int side = (err >= 512) ? 2 : 1;
        setLastError(QStringLiteral("backup: %1").arg(tiError(err, side)));
        return false;
    }
    if (outPath) {
        *outPath = path;
    }
    return true;
}

void TiBridge::restoreBackupPath(const QString &path)
{
    if (!m_connected || m_busy || path.isEmpty()) {
        setLastError(QStringLiteral("Select a backup or .tig file on the computer pane."));
        return;
    }
    if (!localPathIsBackup(path)) {
        setLastError(QStringLiteral("That file is not a TI backup or group."));
        return;
    }

    const QString sendPath = pathWithTiSuffix(path);
    const QFileInfo sendInfo(sendPath);
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Restoring %1…").arg(sendInfo.fileName()));
    setStatus(QStringLiteral("Restore"));
    setLastError({});

    bool ok = false;
    if (m_mockMode) {
        ok = sendMock(sendPath);
    } else {
        ok = restoreBackupNative(sendPath);
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setDetail(QStringLiteral("Restored %1.").arg(sendInfo.fileName()));
        setProgress(1.0);
        setProgressText(QStringLiteral("Restore complete"));
        emit transferFinished(true, QStringLiteral("Restored %1").arg(sendInfo.fileName()));
        if (!m_mockMode) {
            refreshDirectoryNative();
            setProgress(1.0);
            setProgressText(QStringLiteral("Restore complete"));
            setDetail(QStringLiteral("Restored %1.").arg(sendInfo.fileName()));
        }
        m_localFiles.refresh();
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("Restore failed"));
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::restoreBackupNative(const QString &path)
{
    return sendNative(path);
}

void TiBridge::dumpRom()
{
    if (!m_connected || m_busy) {
        return;
    }
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Dumping ROM…"));
    setStatus(QStringLiteral("ROM dump"));
    setLastError({});

    QString outPath;
    bool ok = false;
    if (m_mockMode) {
        QDir().mkpath(m_transferFolder);
        outPath = QDir(m_transferFolder).filePath(QStringLiteral("calculator_dump.rom"));
        QFile file(outPath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QByteArray(64, '\0'));
            file.close();
            ok = true;
        } else {
            setLastError(QStringLiteral("Cannot write mock ROM dump."));
        }
    } else {
        ok = dumpRomNative(&outPath);
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setDetail(QStringLiteral("ROM dump saved: %1").arg(outPath));
        setProgress(1.0);
        setProgressText(QStringLiteral("ROM dump complete"));
        if (m_lastReceivedPath != outPath) {
            m_lastReceivedPath = outPath;
            emit lastReceivedPathChanged();
        }
        m_localFiles.refresh();
        emit transferFinished(true, QStringLiteral("ROM dump saved"));
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("ROM dump failed"));
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::dumpRomNative(QString *outPath)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    const CalcFeatures features = ticalcs_calc_features(m_native->calc);
    if (!(features & OPS_ROMDUMP)) {
        setLastError(QStringLiteral("This calculator does not support ROM dump over USB."));
        return false;
    }
    installUpdateHooks();
    m_native->update.cancel = 0;
    setCableTimeout(300);

    int err = ticalcs_calc_dump_rom_1(m_native->calc);
    if (err) {
        setCableTimeout(50);
        setLastError(QStringLiteral("rom dump send: %1").arg(tiError(err, 1)));
        return false;
    }

    QDir().mkpath(m_transferFolder);
    const QString path = QDir(m_transferFolder).filePath(QStringLiteral("calculator_dump.rom"));
    const QByteArray pathBytes = QFile::encodeName(path);
    err = ticalcs_calc_dump_rom_2(m_native->calc, ROMSIZE_AUTO, pathBytes.constData());
    setCableTimeout(50);
    if (err) {
        setLastError(QStringLiteral(
                         "rom dump: %1. On a CE the calculator must run the ROMDUMP program "
                         "from the home screen after the dumper is sent.")
                         .arg(tiError(err, 1)));
        return false;
    }
    if (outPath) {
        *outPath = path;
    }
    return true;
}

void TiBridge::sendOsPath(const QString &path)
{
    if (!m_supportsOsSend) {
        setLastError(QStringLiteral("OS send is not supported on this calculator."));
        return;
    }
    if (!localPathIsOs(path) && !pathWithTiSuffix(path).endsWith(QLatin1String(".8xu"), Qt::CaseInsensitive)) {
        const QByteArray encoded = QFile::encodeName(path);
        if (!m_libsReady || !tifiles_file_is_os(encoded.constData())) {
            setLastError(QStringLiteral("Select a TI OS file (.8xu) on the computer pane."));
            return;
        }
    }
    sendLocalPath(path);
}

void TiBridge::syncClock()
{
    if (!m_connected || m_busy) {
        return;
    }
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Syncing clock…"));
    setStatus(QStringLiteral("Clock"));
    setLastError({});

    bool ok = false;
    if (m_mockMode) {
        const int offsetMin = QDateTime::currentDateTime().offsetFromUtc() / 60;
        const QString sign = offsetMin >= 0 ? QStringLiteral("+") : QStringLiteral("-");
        const int absMin = qAbs(offsetMin);
        setCalcClock(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))
                     + QStringLiteral(" UTC%1%2:%3")
                           .arg(sign)
                           .arg(absMin / 60, 2, 10, QLatin1Char('0'))
                           .arg(absMin % 60, 2, 10, QLatin1Char('0')));
        ok = true;
    } else {
        ok = syncClockNative();
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setDetail(QStringLiteral("Clock set to PC time: %1").arg(m_calcClock));
        setProgress(1.0);
        setProgressText(QStringLiteral("Clock synced"));
        emit transferFinished(true, QStringLiteral("Clock synced"));
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("Clock sync failed"));
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::syncClockNative()
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    const CalcFeatures features = ticalcs_calc_features(m_native->calc);
    if (!(features & OPS_CLOCK)) {
        setLastError(QStringLiteral("This calculator does not support clock sync over USB."));
        return false;
    }
    installUpdateHooks();

    const QDateTime now = QDateTime::currentDateTime();
    CalcClock clock{};
    clock.year = static_cast<uint16_t>(now.date().year());
    clock.month = static_cast<uint8_t>(now.date().month());
    clock.day = static_cast<uint8_t>(now.date().day());
    clock.hours = static_cast<uint8_t>(now.time().hour());
    clock.minutes = static_cast<uint8_t>(now.time().minute());
    clock.seconds = static_cast<uint8_t>(now.time().second());
    clock.time_format = 24;
    clock.date_format = 1;
    clock.state = 1;

    int err = ticalcs_calc_set_clock(m_native->calc, &clock);
    if (err) {
        setLastError(QStringLiteral("set clock: %1").arg(tiError(err, 1)));
        return false;
    }
    CalcClock readback{};
    err = ticalcs_calc_get_clock(m_native->calc, &readback);
    if (!err) {
        setCalcClock(formatClock(readback));
    } else {
        setCalcClock(formatClock(clock));
    }
    syncClockTimezoneNative();
    return true;
}

bool TiBridge::isCeFamily() const
{
    const CalcModel model = static_cast<CalcModel>(m_calcModel);
    return model == CALC_TI83PCE_USB || model == CALC_TI84PCE_USB || model == CALC_TI82A_USB
        || model == CALC_TI84PT_USB;
}

bool TiBridge::needsGuidedBackup() const
{
    const CalcModel model = static_cast<CalcModel>(m_calcModel);
    return model == CALC_TI82 || model == CALC_TI83 || model == CALC_TI85 || model == CALC_TI86;
}

void TiBridge::refreshCapabilityFlags()
{
    bool folders = false;
    bool osSend = false;
    bool osReceive = false;
    QString guide = QStringLiteral("Backup saves calculator variables and apps.");
    if (m_mockMode) {
        setSupportsFolders(false);
        setSupportsOsSend(false);
        setSupportsOsReceive(false);
        setBackupGuide(QStringLiteral(
            "Mock CE backup writes calculator_backup.tig. Classic TI-82/83/85/86 backups need the calculator LINK menu."));
        return;
    }
    if (m_native && m_native->calc) {
        const CalcFeatures features = ticalcs_calc_features(m_native->calc);
        folders = (features & OPS_NEWFLD) || (features & FTS_FOLDER);
        // CE family advertises OPS_OS, but this platform cannot send or receive a CE OS.
        osSend = (features & OPS_OS) && !isCeFamily();
        osReceive = static_cast<CalcModel>(m_calcModel) == CALC_NSPIRE;
        if (features & FTS_BACKUP) {
            guide = QStringLiteral("This calculator supports a classic RAM backup.");
        } else if (isCeFamily()) {
            guide = QStringLiteral(
                "CE backup writes a .tig group of RAM, archive, and apps. Classic backup is not available on this model.");
        }
        if (needsGuidedBackup()) {
            guide = QStringLiteral(
                "On the calculator, open LINK and start sending the backup, then continue. "
                "The computer waits for that backup. Individual variables cannot be received from the backup view.");
        }
    }
    setSupportsFolders(folders);
    setSupportsOsSend(osSend);
    setSupportsOsReceive(osReceive);
    setBackupGuide(guide);
}

int TiBridge::readExamModeState()
{
    if (!m_native || !m_native->calc) {
        return -1;
    }
    const uint16_t pid = DUSB_PID_PTT_MODE_STATE;
    DUSBCalcParam **params = dusb_cp_new_array(m_native->calc, 1);
    int state = -1;
    int err = dusb_cmd_s_param_request(m_native->calc, 1, &pid);
    if (!err) {
        err = dusb_cmd_r_param_data(m_native->calc, 1, params);
        if (!err && params && params[0] && params[0]->ok && params[0]->size >= 1 && params[0]->data) {
            state = params[0]->data[0] ? 1 : 0;
        }
    }
    dusb_cp_del_array(m_native->calc, 1, params);
    return state;
}

bool TiBridge::syncClockTimezoneNative()
{
    if (!m_native || !m_native->calc) {
        return false;
    }
    const uint16_t pid = DUSB_PID_CLK_TZ;
    DUSBCalcParam **params = dusb_cp_new_array(m_native->calc, 1);
    int err = dusb_cmd_s_param_request(m_native->calc, 1, &pid);
    bool supported = false;
    if (!err) {
        err = dusb_cmd_r_param_data(m_native->calc, 1, params);
        supported = !err && params && params[0] && params[0]->ok && params[0]->size >= 2;
    }
    dusb_cp_del_array(m_native->calc, 1, params);
    if (!supported) {
        return false;
    }

    const int offsetMin = QDateTime::currentDateTime().offsetFromUtc() / 60;
    const int16_t tz = static_cast<int16_t>(offsetMin);
    uint8_t data[2];
    data[0] = static_cast<uint8_t>((static_cast<uint16_t>(tz) >> 8) & 0xFF);
    data[1] = static_cast<uint8_t>(static_cast<uint16_t>(tz) & 0xFF);
    err = dusb_cmd_s_param_set_r_data_ack(m_native->calc, DUSB_PID_CLK_TZ, 2, data);
    if (err) {
        std::fprintf(stderr, "webtlp-qt[usb]: clock timezone set failed: %s\n",
                     qPrintable(tiError(err, 1)));
        std::fflush(stderr);
        return false;
    }
    const QString sign = offsetMin >= 0 ? QStringLiteral("+") : QStringLiteral("-");
    const int absMin = qAbs(offsetMin);
    setCalcClock(m_calcClock + QStringLiteral(" UTC%1%2:%3")
                                  .arg(sign)
                                  .arg(absMin / 60, 2, 10, QLatin1Char('0'))
                                  .arg(absMin % 60, 2, 10, QLatin1Char('0')));
    return true;
}

void TiBridge::leaveExamMode()
{
    if (!m_connected || m_busy) {
        return;
    }
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Leaving exam mode…"));
    setStatus(QStringLiteral("Exam mode"));
    setLastError({});

    bool ok = false;
    if (m_mockMode) {
        ok = true;
        setDetail(QStringLiteral("Mock calculator left exam mode."));
    } else {
        ok = leaveExamModeNative();
    }

    if (ok) {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgress(1.0);
        setProgressText(QStringLiteral("Exam mode cleared"));
        emit transferFinished(true, QStringLiteral("Left exam mode"));
        if (!m_mockMode) {
            refreshDirectoryNative();
            setProgressText(QStringLiteral("Exam mode cleared"));
        }
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("Leave exam mode failed"));
        emit transferFinished(false, m_lastError);
        recoverCableAfterFailure();
    }
    setBusy(false);
}

bool TiBridge::leaveExamModeNative()
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    if (!isCeFamily()) {
        setLastError(QStringLiteral(
            "Leave exam mode is implemented for TI-84 Plus CE / 83 Premium CE. "
            "Installed libticalcs has no Nspire exam-exit API."));
        return false;
    }

    const int state = readExamModeState();
    if (state == 0) {
        setDetail(QStringLiteral("Calculator is not in exam mode."));
        return true;
    }

    // TI documents that a CE leaves exam mode when it receives a file.
    // Installed tilibs have no dedicated leave-exam API, and the PTT set
    // parameter is documented only for enabling exam mode.
    const QString path = QDir(m_transferFolder).filePath(QStringLiteral("EXITPTT.8xp"));
    QDir().mkpath(m_transferFolder);
    FileContent *content = tifiles_content_create_regular(static_cast<CalcModel>(m_calcModel));
    VarEntry *entry = tifiles_ve_create_alloc_data(2);
    if (!content || !entry) {
        setLastError(QStringLiteral("Cannot build the exam-exit program."));
        if (entry) {
            tifiles_ve_delete(entry);
        }
        if (content) {
            tifiles_content_delete_regular(content);
        }
        return false;
    }
    std::strncpy(entry->name, "EXITPTT", sizeof(entry->name) - 1);
    entry->type = TI84p_PRGM;
    entry->data[0] = 0;
    entry->data[1] = 0;
    tifiles_content_add_entry(content, entry);
    const QByteArray pathBytes = QFile::encodeName(path);
    int err = tifiles_file_write_regular(pathBytes.constData(), content, nullptr);
    tifiles_content_delete_regular(content);
    if (err) {
        setLastError(QStringLiteral("exam exit file: %1").arg(tiError(err, 2)));
        return false;
    }

    installUpdateHooks();
    err = ticalcs_calc_send_var2(m_native->calc, MODE_NORMAL, pathBytes.constData());
    if (err) {
        setLastError(QStringLiteral("leave exam mode: %1").arg(tiError(err, err >= 512 ? 2 : 1)));
        return false;
    }

    VarRequest req{};
    std::strncpy(req.name, "EXITPTT", sizeof(req.name) - 1);
    req.type = TI84p_PRGM;
    (void)ticalcs_calc_del_var(m_native->calc, &req);
    QFile::remove(path);

    const int after = readExamModeState();
    if (after == 1) {
        setLastError(QStringLiteral("Calculator is still in exam mode after the file transfer."));
        return false;
    }
    setDetail(QStringLiteral("Left exam mode by sending a file, which is the CE exit path."));
    return true;
}

void TiBridge::clearRemoteKeyQueue()
{
    m_keyGapTimer.stop();
    m_keyGapActive = false;
    m_pendingKeys.clear();
    m_pendingRepeat = false;
}

bool TiBridge::keyQueueBusy() const
{
    return m_keySending || m_keyGapActive || m_frameBusy || !m_pendingKeys.isEmpty();
}

void TiBridge::queueRemoteKey(int key, bool autoRepeat)
{
    // Held keys keep at most one pending repeat and drop extras. A new
    // press replaces that pending repeat. Distinct presses stay queued
    // in order. The queue stays short so a burst cannot wind up.
    if (autoRepeat) {
        if (m_pendingKeys.isEmpty()) {
            m_pendingKeys.append(key);
            m_pendingRepeat = true;
        }
        return;
    }
    if (m_pendingRepeat) {
        m_pendingKeys.clear();
        m_pendingRepeat = false;
    }
    if (m_pendingKeys.size() >= 4) {
        return;
    }
    m_pendingKeys.append(key);
}

void TiBridge::dispatchNextQueuedKey()
{
    if (m_pendingKeys.isEmpty() || m_keySending || m_keyGapActive || m_busy || !m_connected) {
        return;
    }
    const int key = m_pendingKeys.takeFirst();
    m_pendingRepeat = false;
    dispatchRemoteKey(key);
}

void TiBridge::sendRemoteKey(int key, bool autoRepeat)
{
    if (!m_connected || m_busy || key <= 0) {
        return;
    }
    // A key that arrives while the preview is waiting must cancel that
    // capture. The key goes first. The next frame waits until the key
    // queue is empty again.
    m_streamTimer.stop();
    if (keyQueueBusy()) {
        queueRemoteKey(key, autoRepeat);
        return;
    }
    dispatchRemoteKey(key);
}

void TiBridge::dispatchRemoteKey(int key)
{
    m_streamTimer.stop();
    m_keySending = true;
    setLastError({});
    setProgressText(QStringLiteral("Sending key…"));
    bool ok = false;
    if (m_mockMode) {
        ok = true;
        setDetail(QStringLiteral("Mock key 0x%1 sent.").arg(key, 0, 16));
    } else {
        ok = sendRemoteKeyNative(key);
    }
    m_keySending = false;
    if (ok) {
        m_lastRemoteKey = key;
        emit lastRemoteKeyChanged();
        m_keyQuietArmed = true;
        m_keyClock.restart();
        setProgressText(QStringLiteral("Key sent"));
        setDetail(QStringLiteral("Sent remote key 0x%1.").arg(key, 0, 16));
        // send_key waits for the USB ack, which can arrive before the CE
        // finishes the key. Hold the next key for a short gap.
        m_keyGapActive = true;
        m_keyGapTimer.start(120);
    } else {
        clearRemoteKeyQueue();
        recoverCableAfterFailure();
        scheduleScreenFrame();
    }
    setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
}

void TiBridge::finishRemoteKeyGap()
{
    m_keyGapActive = false;
    if (!m_connected || m_busy || m_pendingKeys.isEmpty()) {
        m_pendingKeys.clear();
        m_pendingRepeat = false;
        scheduleScreenFrame();
        return;
    }
    dispatchNextQueuedKey();
}

bool TiBridge::sendRemoteKeyNative(int key)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    const CalcFeatures features = ticalcs_calc_features(m_native->calc);
    if (!(features & OPS_KEYS)) {
        setLastError(QStringLiteral("This calculator does not accept remote keys over USB."));
        return false;
    }
    installUpdateHooks();
    const int err = ticalcs_calc_send_key(m_native->calc, static_cast<uint32_t>(key));
    if (err) {
        setLastError(QStringLiteral("remote key: %1").arg(tiError(err, 1)));
        return false;
    }
    return true;
}

void TiBridge::receiveOs()
{
    if (!m_connected || m_busy) {
        return;
    }
    if (!m_supportsOsReceive) {
        setLastError(QStringLiteral(
            "Receive OS is not supported on this calculator. libticalcs can receive an OS from TI-Nspire."));
        return;
    }
    setBusy(true);
    m_cancelRequested = false;
    resetProgress();
    setProgressText(QStringLiteral("Receiving OS…"));
    setStatus(QStringLiteral("Receive OS"));
    setLastError({});

    QString outPath;
    bool ok = false;
    if (m_mockMode) {
        setLastError(QStringLiteral(
            "Receive OS is a TI-Nspire operation. libticalcs cannot download an OS from a CE."));
    } else {
        ok = receiveOsNative(&outPath);
    }

    if (ok) {
        setStatus(QStringLiteral("Connected"));
        setDetail(QStringLiteral("OS saved: %1").arg(outPath));
        setProgress(1.0);
        setProgressText(QStringLiteral("OS receive complete"));
        if (m_lastReceivedPath != outPath) {
            m_lastReceivedPath = outPath;
            emit lastReceivedPathChanged();
        }
        m_localFiles.refresh();
        emit transferFinished(true, QStringLiteral("OS received"));
    } else {
        setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
        setProgressText(QStringLiteral("OS receive failed"));
        emit transferFinished(false, m_lastError);
        if (!m_mockMode) {
            recoverCableAfterFailure();
        }
    }
    setBusy(false);
}

bool TiBridge::receiveOsNative(QString *outPath)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    if (static_cast<CalcModel>(m_calcModel) != CALC_NSPIRE) {
        setLastError(QStringLiteral(
            "libticalcs can receive an OS from TI-Nspire. CE OS recovery is send-only."));
        return false;
    }
    // Nspire dump_rom_2 fetches ../phoenix/install/TI-Nspire.tnc, the installed OS image.
    installUpdateHooks();
    setCableTimeout(300);
    QDir().mkpath(m_transferFolder);
    const QString path = QDir(m_transferFolder).filePath(QStringLiteral("TI-Nspire.tnc"));
    const QByteArray pathBytes = QFile::encodeName(path);
    (void)ticalcs_calc_dump_rom_1(m_native->calc);
    const int err = ticalcs_calc_dump_rom_2(m_native->calc, ROMSIZE_AUTO, pathBytes.constData());
    setCableTimeout(50);
    if (err) {
        setLastError(QStringLiteral("receive OS: %1").arg(tiError(err, 1)));
        return false;
    }
    if (outPath) {
        *outPath = path;
    }
    return true;
}

void TiBridge::createFolder(const QString &name)
{
    if (!m_connected || m_busy || name.trimmed().isEmpty()) {
        setLastError(QStringLiteral("Enter a folder name."));
        return;
    }
    setBusy(true);
    setLastError({});
    setProgressText(QStringLiteral("Creating folder…"));
    bool ok = false;
    if (m_mockMode) {
        setLastError(QStringLiteral("Mock CE has no folders."));
    } else {
        ok = createFolderNative(name.trimmed());
    }
    if (ok) {
        setDetail(QStringLiteral("Created folder %1.").arg(name.trimmed()));
        setProgressText(QStringLiteral("Folder created"));
        refreshDirectoryNative();
    } else if (!m_mockMode) {
        recoverCableAfterFailure();
    }
    setStatus(m_mockMode ? QStringLiteral("Mock connected") : QStringLiteral("Connected"));
    setBusy(false);
}

bool TiBridge::createFolderNative(const QString &name)
{
    if (!m_native || !m_native->calc) {
        setLastError(QStringLiteral("Not connected."));
        return false;
    }
    const CalcFeatures features = ticalcs_calc_features(m_native->calc);
    if (!((features & OPS_NEWFLD) || (features & FTS_FOLDER))) {
        setLastError(QStringLiteral("This calculator does not use folders."));
        return false;
    }
    VarRequest req{};
    const QByteArray folder = name.toUtf8();
    std::strncpy(req.folder, folder.constData(), sizeof(req.folder) - 1);
    std::strncpy(req.name, folder.constData(), sizeof(req.name) - 1);
    const int err = ticalcs_calc_new_fld(m_native->calc, &req);
    if (err) {
        setLastError(QStringLiteral("new folder: %1").arg(tiError(err, 1)));
        return false;
    }
    return true;
}

QString TiBridge::backupListFromPath(const QString &path) const
{
    if (path.isEmpty() || !m_libsReady) {
        return QStringLiteral("Select a backup file on the computer pane.");
    }
    const QByteArray encoded = QFile::encodeName(path);
    if (!tifiles_file_is_backup(encoded.constData()) && !tifiles_file_is_tigroup(encoded.constData())) {
        return QStringLiteral("That file is not a TI backup or group.");
    }
    if (tifiles_file_is_tigroup(encoded.constData())) {
        TigContent *tig = tifiles_content_create_tigroup(CALC_NONE, 0);
        const int err = tifiles_file_read_tigroup(encoded.constData(), tig);
        if (err) {
            tifiles_content_delete_tigroup(tig);
            return QStringLiteral("Cannot read group: %1").arg(tiError(err, 2));
        }
        QStringList lines;
        lines << QStringLiteral("Group backup: %1 vars, %2 apps")
                     .arg(tig->n_vars)
                     .arg(tig->n_apps);
        for (unsigned int i = 0; i < tig->n_vars && tig->var_entries; ++i) {
            if (tig->var_entries[i]) {
                const TigEntry *te = tig->var_entries[i];
                QString name = te->filename ? QString::fromUtf8(te->filename) : QStringLiteral("?");
                if (te->content.regular && te->content.regular->num_entries > 0 && te->content.regular->entries
                    && te->content.regular->entries[0]) {
                    name = QString::fromUtf8(te->content.regular->entries[0]->name);
                }
                lines << QStringLiteral("VAR  %1").arg(name);
            }
        }
        for (unsigned int i = 0; i < tig->n_apps && tig->app_entries; ++i) {
            if (tig->app_entries[i]) {
                const TigEntry *te = tig->app_entries[i];
                QString name = te->filename ? QString::fromUtf8(te->filename) : QStringLiteral("?");
                if (te->content.flash && te->content.flash->name[0]) {
                    name = QString::fromUtf8(te->content.flash->name);
                }
                lines << QStringLiteral("APP  %1").arg(name);
            }
        }
        tifiles_content_delete_tigroup(tig);
        return lines.join(QLatin1Char('\n'));
    }

    BackupContent *backup = tifiles_content_create_backup(CALC_NONE);
    const int err = tifiles_file_read_backup(encoded.constData(), backup);
    if (err) {
        tifiles_content_delete_backup(backup);
        return QStringLiteral("Cannot read backup: %1").arg(tiError(err, 2));
    }
    const QString text = QStringLiteral(
                             "Backup snapshot\nModel: %1\nComment: %2\n"
                             "This is a read-only backup view. Individual variables cannot be received from it.")
                             .arg(QString::fromUtf8(ticalcs_model_to_string(backup->model)),
                                  QString::fromUtf8(backup->comment));
    tifiles_content_delete_backup(backup);
    return text;
}

void TiBridge::listBackupFile(const QString &path)
{
    setDetail(backupListFromPath(path));
    setLastError({});
}

bool TiBridge::setLocalFolder(const QString &path)
{
    if (!m_localFiles.isExistingDir(path)) {
        setLastError(QStringLiteral("That path is not a folder: %1").arg(path));
        return false;
    }
    m_localFiles.setFolder(path);
    setLastError({});
    return true;
}

bool TiBridge::goUpLocalFolder()
{
    if (!m_localFiles.canGoUp()) {
        setLastError(QStringLiteral("Already at the top of this path."));
        return false;
    }
    m_localFiles.goUp();
    setLastError({});
    return true;
}

bool TiBridge::openLocalFile(int row)
{
    if (row < 0 || row >= m_localFiles.rowCount()) {
        setLastError(QStringLiteral("Select a file on the computer list."));
        return false;
    }
    const QString path = m_localFiles.pathAt(row);
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        setLastError(QStringLiteral("That computer file is not on disk."));
        return false;
    }
    const bool isDir = m_localFiles.isDirAt(row);
    if (!m_localFiles.openIndex(row)) {
        setLastError(QStringLiteral("Could not open %1 with the desktop default application.").arg(path));
        return false;
    }
    setLastError({});
    if (!isDir) {
        setDetail(QStringLiteral("Opened %1").arg(path));
    }
    return true;
}

void TiBridge::clearError()
{
    setLastError({});
}

void TiBridge::resetProgress()
{
    setProgress(0.0);
    setProgressText({});
    m_cancelRequested = false;
}

void TiBridge::setStatus(const QString &status)
{
    if (m_status == status) {
        return;
    }
    m_status = status;
    emit statusChanged();
}

void TiBridge::setDetail(const QString &detail)
{
    if (m_detail == detail) {
        return;
    }
    m_detail = detail;
    emit detailChanged();
}

void TiBridge::setLastError(const QString &error)
{
    if (m_lastError == error) {
        return;
    }
    m_lastError = error;
    emit lastErrorChanged();
}

void TiBridge::setCalcName(const QString &name)
{
    if (m_calcName == name) {
        return;
    }
    m_calcName = name;
    emit calcNameChanged();
}

void TiBridge::setOsVersion(const QString &version)
{
    if (m_osVersion == version) {
        return;
    }
    m_osVersion = version;
    emit osVersionChanged();
}

void TiBridge::setDeviceInfo(const QString &info)
{
    if (m_deviceInfo == info) {
        return;
    }
    m_deviceInfo = info;
    emit deviceInfoChanged();
}

void TiBridge::setCalcClock(const QString &clock)
{
    if (m_calcClock == clock) {
        return;
    }
    m_calcClock = clock;
    emit calcClockChanged();
}

void TiBridge::setBackupGuide(const QString &guide)
{
    if (m_backupGuide == guide) {
        return;
    }
    m_backupGuide = guide;
    emit backupGuideChanged();
}

void TiBridge::setSupportsFolders(bool supported)
{
    if (m_supportsFolders == supported) {
        return;
    }
    m_supportsFolders = supported;
    emit supportsFoldersChanged();
}

void TiBridge::setSupportsOsSend(bool supported)
{
    if (m_supportsOsSend == supported) {
        return;
    }
    m_supportsOsSend = supported;
    emit supportsOsSendChanged();
}

void TiBridge::setSupportsOsReceive(bool supported)
{
    if (m_supportsOsReceive == supported) {
        return;
    }
    m_supportsOsReceive = supported;
    emit supportsOsReceiveChanged();
}

void TiBridge::setConnected(bool connected)
{
    if (m_connected == connected) {
        return;
    }
    m_connected = connected;
    emit connectedChanged();
}

void TiBridge::setBusy(bool busy)
{
    if (m_busy == busy) {
        return;
    }
    m_busy = busy;
    emit busyChanged();
    if (busy) {
        m_streamTimer.stop();
    } else {
        scheduleScreenFrame();
    }
}

void TiBridge::setMockMode(bool mock)
{
    if (m_mockMode == mock) {
        return;
    }
    m_mockMode = mock;
    emit mockModeChanged();
}

void TiBridge::setUsbAvailable(bool available)
{
    if (m_usbAvailable == available) {
        return;
    }
    m_usbAvailable = available;
    emit usbAvailableChanged();
}

void TiBridge::setNeedsReconnect(bool needed)
{
    if (m_needsReconnect == needed) {
        return;
    }
    m_needsReconnect = needed;
    emit needsReconnectChanged();
}

void TiBridge::setProgress(double value)
{
    value = qBound(0.0, value, 1.0);
    if (qFuzzyCompare(m_progress, value)) {
        return;
    }
    m_progress = value;
    emit progressChanged();
}

void TiBridge::setProgressText(const QString &text)
{
    if (m_progressText == text) {
        return;
    }
    m_progressText = text;
    emit progressTextChanged();
}
