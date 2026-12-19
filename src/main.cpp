#include "KeyTranslate.h"
#include "TiBridge.h"

extern "C" {
#include <tifiles.h>
}

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QColor>
#include <QGuiApplication>
#include <QImage>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickImageProvider>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <cstdlib>

namespace {

void stderrMessageHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    const char *level = "info";
    switch (type) {
    case QtDebugMsg:
        level = "debug";
        break;
    case QtInfoMsg:
        level = "info";
        break;
    case QtWarningMsg:
        level = "warn";
        break;
    case QtCriticalMsg:
        level = "critical";
        break;
    case QtFatalMsg:
        level = "fatal";
        break;
    }
    const QByteArray local = msg.toLocal8Bit();
    if (ctx.file && ctx.file[0] != '\0') {
        std::fprintf(stderr, "webtlp-qt[%s]: %s (%s:%d)\n", level, local.constData(), ctx.file, ctx.line);
    } else {
        std::fprintf(stderr, "webtlp-qt[%s]: %s\n", level, local.constData());
    }
    std::fflush(stderr);
}

void ensurePortableGraphicsDefaults()
{
    // Must run before QGuiApplication. Kubuntu/Plasma Wayland + bundled Qt 6.4 often
    // creates a titled window whose scenegraph never paints (black/blank, no stderr).
    // Prefer the software renderer and X11/XWayland unless the user opts into GL/Wayland.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")
        && qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND")
        && qgetenv("WEBTILP_GL") != QByteArrayLiteral("1")) {
        qputenv("QT_QUICK_BACKEND", "software");
    }
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")
        && qgetenv("WEBTILP_WAYLAND") != QByteArrayLiteral("1")) {
        qputenv("QT_QPA_PLATFORM", "xcb");
    }
}

int runSmokeMock(TiBridge &bridge)
{
    qputenv("WEBTILP_MOCK", "1");
    bridge.enableMockPreview();
    if (!bridge.connected() || !bridge.mockMode()) {
        std::fprintf(stderr, "smoke: mock connect failed\n");
        return 2;
    }
    if (bridge.supportsOsSend() || bridge.supportsOsReceive()) {
        std::fprintf(stderr, "smoke: mock CE should not offer OS send or OS receive\n");
        return 2;
    }

    const QString dir = bridge.transferFolder();
    QDir().mkpath(dir);
    const QString sample = QDir(dir).filePath(QStringLiteral("SMOKE.8xp"));
    {
        QFile f(sample);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::fprintf(stderr, "smoke: cannot write sample\n");
            return 3;
        }
        f.write("WebTILP smoke sample\n");
    }

    // Receive used to save programs with no suffix (CE2048). Those files
    // still have a TI header and must count as sendable local TI files.
    const QString extensionless = QDir(dir).filePath(QStringLiteral("CE2048"));
    {
        QFile f(extensionless);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::fprintf(stderr, "smoke: cannot write extensionless TI sample\n");
            return 3;
        }
        QByteArray payload("**TI83F*", 8);
        payload.append(char(0x1A));
        payload.append(char(0x0A));
        payload.append(char(0x00));
        payload.append(QByteArray(42, '\0'));
        payload.append(QByteArray(2, '\0'));
        f.write(payload);
    }
    bridge.localFiles()->refresh();
    int extensionlessRow = -1;
    for (int i = 0; i < bridge.localFiles()->rowCount(); ++i) {
        if (bridge.localFiles()->pathAt(i) == extensionless) {
            extensionlessRow = i;
            break;
        }
    }
    if (extensionlessRow < 0 || !bridge.localFiles()->isTiFileAt(extensionlessRow)) {
        std::fprintf(stderr, "smoke: extensionless received program is not a sendable TI file\n");
        return 3;
    }

    bridge.sendLocalPath(sample);
    if (!bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: send failed: %s\n", qPrintable(bridge.lastError()));
        return 4;
    }

    bridge.sendLocalPath(extensionless);
    if (!bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: extensionless send failed: %s\n", qPrintable(bridge.lastError()));
        return 4;
    }
    const QString renamed = extensionless + QStringLiteral(".8xp");
    if (!QFile::exists(extensionless)) {
        std::fprintf(stderr, "smoke: send renamed away the original extensionless TI file\n");
        return 4;
    }
    if (!QFile::exists(renamed)) {
        std::fprintf(stderr, "smoke: send did not copy extensionless TI file to %s\n",
                     qPrintable(renamed));
        return 4;
    }
    if (tifiles_file_get_model(QFile::encodeName(renamed).constData()) == CALC_NONE) {
        std::fprintf(stderr, "smoke: tifiles still sees no calc model for %s\n",
                     qPrintable(renamed));
        return 4;
    }
    if (bridge.progressText().startsWith(QStringLiteral("Parsing "))) {
        std::fprintf(stderr, "smoke: progress text left as dirlist label: %s\n",
                     qPrintable(bridge.progressText()));
        return 4;
    }
    if (bridge.progressText() != QStringLiteral("Send complete")) {
        std::fprintf(stderr, "smoke: send-complete status missing: %s\n",
                     qPrintable(bridge.progressText()));
        return 4;
    }

    bridge.files()->selectRow(0);
    bridge.receiveSelectedCalcFile();
    if (!bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: receive failed: %s\n", qPrintable(bridge.lastError()));
        return 5;
    }

    bridge.takeScreenshot();
    if (!bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: screenshot failed: %s\n", qPrintable(bridge.lastError()));
        return 6;
    }
    bridge.startScreenStream();
    {
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 500 && !bridge.hasScreenFrame()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    if (!bridge.screenStreaming() || !bridge.hasScreenFrame() || !bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: screen preview failed: %s\n", qPrintable(bridge.lastError()));
        return 6;
    }
    const int firstFrame = bridge.screenFrameId();
    bridge.sendRemoteKey(0x02);
    {
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 400 && bridge.lastRemoteKey() != 0x02) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    if (bridge.lastRemoteKey() != 0x02 || !bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: key during screen preview failed: %s\n",
                     qPrintable(bridge.lastError()));
        return 6;
    }
    {
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 1500) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    if (!bridge.screenStreaming() || bridge.screenFrameId() != firstFrame) {
        std::fprintf(stderr, "smoke: screen preview captured again before the 4 second gap\n");
        return 6;
    }
    {
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 4500 && bridge.screenFrameId() == firstFrame) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    if (!bridge.screenStreaming() || bridge.screenFrameId() == firstFrame || !bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: screen preview did not capture a later frame: %s\n",
                     qPrintable(bridge.lastError()));
        return 6;
    }
    bridge.stopScreenStream();
    if (bridge.screenStreaming() || !bridge.connected()) {
        std::fprintf(stderr, "smoke: stopping screen preview dropped the mock connection\n");
        return 6;
    }
    bridge.clearError();

    if (bridge.deviceInfo().isEmpty() || bridge.deviceInfo() == QStringLiteral("—")) {
        std::fprintf(stderr, "smoke: device info missing after mock connect\n");
        return 7;
    }
    bridge.refreshDeviceInfo();
    if (!bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: device info failed: %s\n", qPrintable(bridge.lastError()));
        return 7;
    }

    bridge.syncClock();
    if (!bridge.lastError().isEmpty() || bridge.calcClock() == QStringLiteral("—")) {
        std::fprintf(stderr, "smoke: clock sync failed: %s\n", qPrintable(bridge.lastError()));
        return 8;
    }

    bridge.receiveBackup();
    if (!bridge.lastError().isEmpty() || !QFile::exists(bridge.lastReceivedPath())) {
        std::fprintf(stderr, "smoke: backup failed: %s\n", qPrintable(bridge.lastError()));
        return 9;
    }

    bridge.dumpRom();
    if (!bridge.lastError().isEmpty() || !QFile::exists(bridge.lastReceivedPath())) {
        std::fprintf(stderr, "smoke: ROM dump failed: %s\n", qPrintable(bridge.lastError()));
        return 10;
    }

    const int beforeDelete = bridge.files()->rowCount();
    bridge.files()->selectRow(0);
    const QString doomed = bridge.selectedCalcLabel();
    bridge.deleteSelectedCalcFile();
    if (!bridge.lastError().isEmpty() || bridge.files()->rowCount() != beforeDelete - 1) {
        std::fprintf(stderr, "smoke: delete failed for %s: %s\n",
                     qPrintable(doomed), qPrintable(bridge.lastError()));
        return 11;
    }

    bridge.reconnectCalculator();
    if (!bridge.connected() || !bridge.mockMode()) {
        std::fprintf(stderr, "smoke: mock reconnect failed\n");
        return 12;
    }

    bridge.files()->selectRow(0);
    bridge.files()->toggleRow(1);
    if (bridge.files()->selectedCount() < 2) {
        std::fprintf(stderr, "smoke: multi-select did not keep two calculator rows\n");
        return 13;
    }
    bridge.receiveSelectedCalcFile();
    if (!bridge.lastError().isEmpty() || bridge.progressText() != QStringLiteral("Receive complete")) {
        std::fprintf(stderr, "smoke: multi-select receive failed: %s\n", qPrintable(bridge.lastError()));
        return 13;
    }

    bridge.leaveExamMode();
    if (!bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: leave exam mode failed: %s\n", qPrintable(bridge.lastError()));
        return 14;
    }
    bridge.sendRemoteKey(0x05);
    if (!bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: remote key failed: %s\n", qPrintable(bridge.lastError()));
        return 15;
    }
    for (int i = 0; i < 8; ++i) {
        bridge.sendRemoteKey(0x04, true);
    }
    {
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 400) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    if (!bridge.lastError().isEmpty() || !bridge.connected()) {
        std::fprintf(stderr, "smoke: held remote key repeat failed: %s\n",
                     qPrintable(bridge.lastError()));
        return 15;
    }
    bridge.sendRemoteKey(0x05);
    if (!bridge.lastError().isEmpty() || bridge.lastRemoteKey() != 0x05) {
        std::fprintf(stderr, "smoke: remote key after the earlier repeat failed: %s\n",
                     qPrintable(bridge.lastError()));
        return 15;
    }
    bridge.receiveOs();
    if (bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: mock CE should refuse OS receive\n");
        return 16;
    }
    bridge.clearError();
    bridge.sendOsPath(QStringLiteral("CE.8eu"));
    if (bridge.lastError().isEmpty()) {
        std::fprintf(stderr, "smoke: mock CE should refuse OS send\n");
        return 16;
    }
    bridge.clearError();

    bridge.files()->setSortKey(QStringLiteral("size"));
    bridge.files()->setSortDescending(false);
    if (bridge.files()->rowCount() < 2
        || bridge.files()->entryAt(0).size > bridge.files()->entryAt(1).size) {
        std::fprintf(stderr, "smoke: calculator size sort failed\n");
        return 17;
    }
    bridge.files()->setSortKey(QStringLiteral("name"));
    bridge.files()->setSortDescending(true);
    if (bridge.files()->rowCount() < 2
        || QString::compare(bridge.files()->entryAt(0).name, bridge.files()->entryAt(1).name,
                            Qt::CaseInsensitive) < 0) {
        std::fprintf(stderr, "smoke: calculator name descending sort failed\n");
        return 17;
    }
    bridge.files()->setSortDescending(false);
    bridge.localFiles()->setSortKey(QStringLiteral("size"));
    bridge.localFiles()->setSortDescending(true);
    bridge.localFiles()->setSortKey(QStringLiteral("name"));
    bridge.localFiles()->setSortDescending(false);

    const QString startFolder = bridge.localFiles()->folder();
    const QString childFolder = QDir(startFolder).filePath(QStringLiteral("nav-smoke"));
    QDir().mkpath(childFolder);
    bridge.localFiles()->refresh();
    const int childRow = bridge.localFiles()->rowForPath(childFolder);
    if (childRow < 0 || !bridge.openLocalFile(childRow)
        || bridge.localFiles()->folder() != childFolder) {
        std::fprintf(stderr, "smoke: enter local folder failed\n");
        return 18;
    }
    if (!bridge.goUpLocalFolder() || bridge.localFiles()->folder() != startFolder) {
        std::fprintf(stderr, "smoke: Up/parent failed from %s\n",
                     qPrintable(bridge.localFiles()->folder()));
        return 18;
    }
    if (!bridge.setLocalFolder(childFolder) || bridge.localFiles()->folder() != childFolder) {
        std::fprintf(stderr, "smoke: typed local path failed\n");
        return 18;
    }
    if (!bridge.setLocalFolder(startFolder)) {
        std::fprintf(stderr, "smoke: restore local path failed\n");
        return 18;
    }

    bridge.disconnectCalculator();
    std::printf("smoke: ok (mock send/recv/screenshot/delete/backup/rom/clock/exam/keys/sort/nav)\n");
    return 0;
}

QString formatQmlErrors(const QList<QQmlError> &errors)
{
    QStringList lines;
    for (const QQmlError &err : errors) {
        lines << err.toString();
    }
    return lines.join(QLatin1Char('\n'));
}

bool loadFallbackErrorUi(QQmlApplicationEngine &engine, const QString &detail)
{
    const QString escaped = QString(detail).replace(QLatin1Char('\\'), QStringLiteral("\\\\"))
                                .replace(QLatin1Char('"'), QStringLiteral("\\\""))
                                .replace(QLatin1Char('\n'), QStringLiteral("\\n"));
    const QString qml = QStringLiteral(
        "import QtQuick\n"
        "import QtQuick.Controls\n"
        "ApplicationWindow {\n"
        "  visible: true\n"
        "  width: 720\n"
        "  height: 420\n"
        "  title: \"WebTILP — UI failed to load\"\n"
        "  color: \"#1a1020\"\n"
        "  Column {\n"
        "    anchors.fill: parent\n"
        "    anchors.margins: 24\n"
        "    spacing: 12\n"
        "    Text {\n"
        "      text: \"WebTILP UI failed to load\"\n"
        "      color: \"#ff8e8e\"\n"
        "      font.pixelSize: 22\n"
        "      font.bold: true\n"
        "    }\n"
        "    Text {\n"
        "      width: parent.width\n"
        "      wrapMode: Text.Wrap\n"
        "      color: \"#e8edf5\"\n"
        "      font.pixelSize: 13\n"
        "      text: \"%1\"\n"
        "    }\n"
        "    Text {\n"
        "      width: parent.width\n"
        "      wrapMode: Text.Wrap\n"
        "      color: \"#98a4bb\"\n"
        "      font.pixelSize: 12\n"
        "      text: \"Details were also printed to the terminal. Try: WEBTILP_GL=0 QT_QPA_PLATFORM=xcb\"\n"
        "    }\n"
        "  }\n"
        "}\n")
                            .arg(escaped);

    engine.loadData(qml.toUtf8(), QUrl(QStringLiteral("qrc:/webtlp/FallbackError.qml")));
    return !engine.rootObjects().isEmpty();
}

int countNonNearBlackPixels(const QImage &img)
{
    if (img.isNull()) {
        return 0;
    }
    const QImage rgba = img.convertToFormat(QImage::Format_RGB32);
    int lit = 0;
    const int stepX = qMax(1, rgba.width() / 64);
    const int stepY = qMax(1, rgba.height() / 64);
    for (int y = 0; y < rgba.height(); y += stepY) {
        const auto *line = reinterpret_cast<const QRgb *>(rgba.constScanLine(y));
        for (int x = 0; x < rgba.width(); x += stepX) {
            const QRgb px = line[x];
            const int r = qRed(px);
            const int g = qGreen(px);
            const int b = qBlue(px);
            // Theme bg is ~#0d1117 — treat only near-pure black as "unpainted".
            if (r + g + b > 24) {
                ++lit;
            }
        }
    }
    return lit;
}

} // namespace

int main(int argc, char *argv[])
{
    qInstallMessageHandler(stderrMessageHandler);
    ensurePortableGraphicsDefaults();

    const bool smoke = argc > 1 && QByteArray(argv[1]) == QByteArrayLiteral("--smoke-mock");
    const bool uiCheck = argc > 1 && QByteArray(argv[1]) == QByteArrayLiteral("--ui-check");
    if (argc > 1 && QByteArray(argv[1]) == QByteArrayLiteral("--version")) {
        std::printf("WebTILP %s\n", WEBTILP_VERSION);
        return 0;
    }

    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("WebTILP"));
    QGuiApplication::setApplicationName(QStringLiteral("WebTILP Qt"));
    QGuiApplication::setApplicationVersion(QStringLiteral(WEBTILP_VERSION));

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QPalette dark;
    dark.setColor(QPalette::Window, QColor(QStringLiteral("#151a23")));
    dark.setColor(QPalette::WindowText, QColor(QStringLiteral("#e8edf5")));
    dark.setColor(QPalette::Base, QColor(QStringLiteral("#1c2230")));
    dark.setColor(QPalette::Text, QColor(QStringLiteral("#e8edf5")));
    dark.setColor(QPalette::Button, QColor(QStringLiteral("#1c2230")));
    dark.setColor(QPalette::ButtonText, QColor(QStringLiteral("#e8edf5")));
    dark.setColor(QPalette::Highlight, QColor(QStringLiteral("#5bd2c3")));
    dark.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#0d1117")));
    dark.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#98a4bb")));
    QGuiApplication::setPalette(dark);

    if (smoke || uiCheck || qEnvironmentVariableIsSet("WEBTILP_MOCK")
        || qEnvironmentVariableIsSet("WEBTILP_FORCE_MOCK")) {
        qputenv("WEBTILP_MOCK", "1");
    }

    TiBridge bridge;

    if (smoke) {
        return runSmokeMock(bridge);
    }

    if (uiCheck) {
        bridge.enableMockPreview();
    }

    KeyTranslate keyTranslate;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("tiBridge"), &bridge);
    engine.rootContext()->setContextProperty(QStringLiteral("keyTranslate"), &keyTranslate);

    class LiveScreenProvider : public QQuickImageProvider
    {
    public:
        explicit LiveScreenProvider(TiBridge *bridge)
            : QQuickImageProvider(QQuickImageProvider::Image)
            , m_bridge(bridge)
        {
        }

        QImage requestImage(const QString &, QSize *size, const QSize &requestedSize) override
        {
            QImage frame = m_bridge ? m_bridge->screenFrame() : QImage();
            if (size) {
                *size = frame.size();
            }
            if (!frame.isNull() && requestedSize.isValid()) {
                return frame.scaled(requestedSize, Qt::KeepAspectRatio, Qt::FastTransformation);
            }
            return frame;
        }

    private:
        TiBridge *m_bridge = nullptr;
    };
    engine.addImageProvider(QStringLiteral("livescreen"), new LiveScreenProvider(&bridge));

    const QUrl url(QStringLiteral(WEBTILP_MAIN_QML));
    QList<QQmlError> collectedWarnings;
    QObject::connect(
        &engine,
        &QQmlEngine::warnings,
        &app,
        [&collectedWarnings](const QList<QQmlError> &warnings) {
            collectedWarnings.append(warnings);
            for (const QQmlError &err : warnings) {
                std::fprintf(stderr, "webtlp-qt[qml]: %s\n", qPrintable(err.toString()));
            }
            std::fflush(stderr);
        });

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreated,
        &app,
        [&](QObject *obj, const QUrl &objUrl) {
            if (url != objUrl) {
                return;
            }
            if (!obj) {
                const QString detail = formatQmlErrors(collectedWarnings);
                std::fprintf(stderr,
                             "webtlp-qt[critical]: failed to create root object for %s\n%s\n",
                             qPrintable(url.toString()),
                             qPrintable(detail));
                std::fflush(stderr);
                if (!loadFallbackErrorUi(engine,
                                         detail.isEmpty()
                                             ? QStringLiteral(
                                                   "QQmlApplicationEngine::objectCreated returned null")
                                             : detail)) {
                    QCoreApplication::exit(1);
                }
            }
        },
        Qt::QueuedConnection);

    std::fprintf(stderr,
                 "webtlp-qt[info]: loading %s (platform=%s quick=%s)\n",
                 qPrintable(url.toString()),
                 qgetenv("QT_QPA_PLATFORM").constData(),
                 qgetenv("QT_QUICK_BACKEND").constData());
    std::fflush(stderr);

    engine.load(url);

    if (engine.rootObjects().isEmpty()) {
        const QString detail = formatQmlErrors(collectedWarnings);
        std::fprintf(stderr,
                     "webtlp-qt[critical]: engine.rootObjects() empty after load\n%s\n",
                     qPrintable(detail));
        std::fflush(stderr);
        if (!loadFallbackErrorUi(engine,
                                 detail.isEmpty() ? QStringLiteral("No root objects after engine.load")
                                                  : detail)) {
            return 1;
        }
    }

    for (QObject *obj : engine.rootObjects()) {
        if (auto *win = qobject_cast<QQuickWindow *>(obj)) {
            QObject::connect(
                win,
                &QQuickWindow::sceneGraphError,
                &app,
                [](QQuickWindow::SceneGraphError, const QString &message) {
                    std::fprintf(stderr, "webtlp-qt[critical]: scenegraph error: %s\n", qPrintable(message));
                    std::fflush(stderr);
                });
        }
    }

    if (uiCheck) {
        QTimer::singleShot(700, &app, [&]() {
            QQuickWindow *win = nullptr;
            for (QObject *obj : engine.rootObjects()) {
                win = qobject_cast<QQuickWindow *>(obj);
                if (win) {
                    break;
                }
            }
            if (!win) {
                std::fprintf(stderr, "ui-check: no QQuickWindow root\n");
                QCoreApplication::exit(11);
                return;
            }
            if (win->title() != QStringLiteral("WebTILP")) {
                std::fprintf(stderr, "ui-check: FAIL OS window title is not WebTILP\n");
                QCoreApplication::exit(11);
                return;
            }
            const QList<QObject *> texts = win->findChildren<QObject *>();
            for (QObject *obj : texts) {
                const QString text = obj->property("text").toString();
                if (text == QStringLiteral("Send and receive TI files over native USB")
                    || text == QStringLiteral("WebTILP")) {
                    std::fprintf(stderr, "ui-check: FAIL in-window WebTILP header is still visible\n");
                    QCoreApplication::exit(11);
                    return;
                }
            }
            std::fprintf(stderr, "ui-check: OS window title kept, in-window header removed\n");
            QObject *summary = win->findChild<QObject *>(QStringLiteral("backendSummary"));
            if (!summary || !summary->property("text").toString().startsWith(QStringLiteral("WebTILP " WEBTILP_VERSION))) {
                std::fprintf(stderr, "ui-check: FAIL footer does not show WebTILP %s\n", WEBTILP_VERSION);
                QCoreApplication::exit(11);
                return;
            }
            std::fprintf(stderr, "ui-check: footer shows WebTILP %s\n", WEBTILP_VERSION);
            const QImage img = win->grabWindow();
            const QString out = QDir::temp().filePath(QStringLiteral("webtlp-ui-check.png"));
            if (!img.save(out)) {
                std::fprintf(stderr, "ui-check: failed to save %s\n", qPrintable(out));
                QCoreApplication::exit(12);
                return;
            }
            const int lit = countNonNearBlackPixels(img);
            std::fprintf(stderr,
                         "ui-check: saved %s (%dx%d) litSamples=%d\n",
                         qPrintable(out),
                         img.width(),
                         img.height(),
                         lit);
            if (lit < 8) {
                std::fprintf(stderr, "ui-check: FAIL window appears unpainted/black\n");
                QCoreApplication::exit(13);
                return;
            }

            const QString dir = bridge.transferFolder();
            QDir().mkpath(dir);
            const QString received = QDir(dir).filePath(QStringLiteral("CE2048"));
            {
                QFile f(received);
                if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    std::fprintf(stderr, "ui-check: cannot write CE2048 sample\n");
                    QCoreApplication::exit(14);
                    return;
                }
                QByteArray payload("**TI83F*", 8);
                payload.append(char(0x1A));
                payload.append(char(0x0A));
                payload.append(char(0x00));
                payload.append(QByteArray(42, '\0'));
                payload.append(QByteArray(2, '\0'));
                f.write(payload);
            }
            bridge.localFiles()->refresh();
            int row = bridge.localFiles()->rowForPath(received);
            QObject *home = win->findChild<QObject *>(QStringLiteral("homeContent"));
            QObject *sendBtn = win->findChild<QObject *>(QStringLiteral("sendButton"));
            if (!home || !sendBtn || row < 0) {
                std::fprintf(stderr, "ui-check: missing home/send/local row for CE2048\n");
                QCoreApplication::exit(15);
                return;
            }
            home->setProperty("localSelected", row);
            bridge.files()->selectRow(-1);
            QCoreApplication::processEvents();
            if (!sendBtn->property("enabled").toBool()) {
                std::fprintf(stderr,
                             "ui-check: FAIL Send stayed disabled for selected local TI file CE2048\n");
                QCoreApplication::exit(16);
                return;
            }
            std::fprintf(stderr, "ui-check: Send enabled for selected local CE2048 (no calc selection required)\n");

            QObject *deleteBtn = win->findChild<QObject *>(QStringLiteral("deleteButton"));
            QObject *paneDeleteBtn = win->findChild<QObject *>(QStringLiteral("calcPaneDelete"));
            bridge.files()->selectRow(0);
            QCoreApplication::processEvents();
            if (!deleteBtn || !deleteBtn->property("enabled").toBool()) {
                std::fprintf(stderr, "ui-check: FAIL Delete stayed disabled for selected calculator item\n");
                QCoreApplication::exit(18);
                return;
            }
            if (paneDeleteBtn) {
                std::fprintf(stderr, "ui-check: FAIL calculator pane still has a second Delete button\n");
                QCoreApplication::exit(19);
                return;
            }
            std::fprintf(stderr, "ui-check: Delete enabled for selected calculator item\n");

            QObject *keysBtn = win->findChild<QObject *>(QStringLiteral("keysButton"));
            if (!keysBtn || !keysBtn->property("enabled").toBool()) {
                std::fprintf(stderr, "ui-check: FAIL remote keys button missing or disabled\n");
                QCoreApplication::exit(20);
                return;
            }
            std::fprintf(stderr, "ui-check: Keys button enabled while mock-connected\n");

            QObject *computerSort = win->findChild<QObject *>(QStringLiteral("computerSort"));
            QObject *calcSort = win->findChild<QObject *>(QStringLiteral("calcSort"));
            if (!computerSort || !calcSort) {
                std::fprintf(stderr, "ui-check: FAIL sort controls missing\n");
                QCoreApplication::exit(21);
                return;
            }
            std::fprintf(stderr, "ui-check: sort controls present on both lists\n");

            QObject *computerType = win->findChild<QObject *>(QStringLiteral("computerTypeHeader"));
            QObject *calcType = win->findChild<QObject *>(QStringLiteral("calcTypeHeader"));
            if (!computerType || !computerType->property("visible").toBool()
                || !calcType || !calcType->property("visible").toBool()) {
                std::fprintf(stderr, "ui-check: FAIL Type column header missing\n");
                QCoreApplication::exit(24);
                return;
            }
            std::fprintf(stderr, "ui-check: Type column headers visible on both lists\n");

            QObject *openBtn = win->findChild<QObject *>(QStringLiteral("computerOpen"));
            if (!openBtn || !openBtn->property("visible").toBool()) {
                std::fprintf(stderr, "ui-check: FAIL computer Open button missing\n");
                QCoreApplication::exit(25);
                return;
            }
            std::fprintf(stderr, "ui-check: computer Open button present\n");

            QObject *upBtn = win->findChild<QObject *>(QStringLiteral("computerUp"));
            QObject *browseBtn = win->findChild<QObject *>(QStringLiteral("computerBrowse"));
            QObject *pathField = win->findChild<QObject *>(QStringLiteral("computerPathField"));
            if (!upBtn || !browseBtn || !pathField) {
                std::fprintf(stderr, "ui-check: FAIL Up, Browse, or path field missing\n");
                QCoreApplication::exit(26);
                return;
            }
            const QString startFolder = bridge.localFiles()->folder();
            const QString childFolder = QDir(startFolder).filePath(QStringLiteral("nav-ui"));
            QDir().mkpath(childFolder);
            bridge.localFiles()->refresh();
            const int childRow = bridge.localFiles()->rowForPath(childFolder);
            if (childRow < 0 || !bridge.openLocalFile(childRow)
                || bridge.localFiles()->folder() != childFolder) {
                std::fprintf(stderr, "ui-check: FAIL could not enter local folder\n");
                QCoreApplication::exit(26);
                return;
            }
            QCoreApplication::processEvents();
            if (!upBtn->property("enabled").toBool()
                || !QMetaObject::invokeMethod(upBtn, "clicked")
                || bridge.localFiles()->folder() != startFolder) {
                std::fprintf(stderr, "ui-check: FAIL Up did not return to parent folder\n");
                QCoreApplication::exit(26);
                return;
            }
            std::fprintf(stderr, "ui-check: Up returned to parent folder\n");

            QObject *groupConnection = win->findChild<QObject *>(QStringLiteral("groupConnection"));
            QObject *groupScreen = win->findChild<QObject *>(QStringLiteral("groupScreen"));
            QObject *groupDevice = win->findChild<QObject *>(QStringLiteral("groupDevice"));
            QObject *groupStorage = win->findChild<QObject *>(QStringLiteral("groupStorage"));
            if (!groupConnection || !groupScreen || !groupDevice || !groupStorage) {
                std::fprintf(stderr, "ui-check: FAIL action button groups missing\n");
                QCoreApplication::exit(27);
                return;
            }
            std::fprintf(stderr, "ui-check: connection, screen, device, and storage groups present\n");

            QObject *sendOsBtn = win->findChild<QObject *>(QStringLiteral("sendOsButton"));
            QObject *receiveOsBtn = win->findChild<QObject *>(QStringLiteral("receiveOsButton"));
            if (!sendOsBtn || !receiveOsBtn
                || sendOsBtn->property("enabled").toBool()
                || receiveOsBtn->property("enabled").toBool()) {
                std::fprintf(stderr, "ui-check: FAIL OS buttons should be greyed out on mock CE\n");
                QCoreApplication::exit(28);
                return;
            }
            std::fprintf(stderr, "ui-check: Send OS and Receive OS greyed out on mock CE\n");

            const QImage sendImg = win->grabWindow();
            const QString sendOut = QDir::temp().filePath(QStringLiteral("webtlp-ui-check-send.png"));
            if (!sendImg.save(sendOut)) {
                std::fprintf(stderr, "ui-check: failed to save %s\n", qPrintable(sendOut));
                QCoreApplication::exit(17);
                return;
            }
            std::fprintf(stderr, "ui-check: saved %s\n", qPrintable(sendOut));

            QObject *infoDialog = win->findChild<QObject *>(QStringLiteral("infoDialog"));
            if (!infoDialog || !QMetaObject::invokeMethod(infoDialog, "open")) {
                std::fprintf(stderr, "ui-check: FAIL calculator info dialog missing\n");
                QCoreApplication::exit(22);
                return;
            }
            QCoreApplication::processEvents();
            const QImage infoImg = win->grabWindow();
            const QString infoOut = QDir::temp().filePath(QStringLiteral("webtlp-ui-check-info.png"));
            if (!infoImg.save(infoOut)) {
                std::fprintf(stderr, "ui-check: failed to save %s\n", qPrintable(infoOut));
                QCoreApplication::exit(23);
                return;
            }
            std::fprintf(stderr, "ui-check: saved %s\n", qPrintable(infoOut));

            if (infoDialog) {
                QMetaObject::invokeMethod(infoDialog, "close");
                QCoreApplication::processEvents();
            }
            QObject *keysDialog = win->findChild<QObject *>(QStringLiteral("keysDialog"));
            if (!keysDialog || !QMetaObject::invokeMethod(keysDialog, "open")) {
                std::fprintf(stderr, "ui-check: FAIL remote keys dialog missing\n");
                QCoreApplication::exit(29);
                return;
            }
            QCoreApplication::processEvents();
            QObject *ceKeypad = win->findChild<QObject *>(QStringLiteral("ceKeypad"));
            if (!ceKeypad) {
                std::fprintf(stderr, "ui-check: FAIL CE keypad missing\n");
                QCoreApplication::exit(29);
                return;
            }
            QObject *modSecond = win->findChild<QObject *>(QStringLiteral("modifierSecond"));
            QObject *modAlpha = win->findChild<QObject *>(QStringLiteral("modifierAlpha"));
            QObject *modLock = win->findChild<QObject *>(QStringLiteral("modifierAlphaLock"));
            if (!modSecond || !modAlpha || !modLock) {
                std::fprintf(stderr, "ui-check: FAIL modifier status missing\n");
                QCoreApplication::exit(30);
                return;
            }
            std::fprintf(stderr, "ui-check: 2nd, alpha, and alpha lock status present\n");
            const int keyBeforeModifiers = bridge.lastRemoteKey();
            if (!QMetaObject::invokeMethod(ceKeypad, "pressSecond")) {
                std::fprintf(stderr, "ui-check: FAIL 2nd key was not handled\n");
                QCoreApplication::exit(30);
                return;
            }
            QCoreApplication::processEvents();
            if (!QMetaObject::invokeMethod(ceKeypad, "pressAlpha")) {
                std::fprintf(stderr, "ui-check: FAIL ALPHA key was not handled\n");
                QCoreApplication::exit(30);
                return;
            }
            QCoreApplication::processEvents();
            if (!ceKeypad->property("alphaLock").toBool()
                || bridge.lastRemoteKey() == 0x36 || bridge.lastRemoteKey() == 0x30
                || bridge.lastRemoteKey() != keyBeforeModifiers
                || !bridge.lastError().isEmpty()) {
                std::fprintf(stderr, "ui-check: FAIL 2nd then ALPHA did not set alpha lock, or a cooked modifier code was sent\n");
                QCoreApplication::exit(30);
                return;
            }
            std::fprintf(stderr, "ui-check: 2nd then ALPHA set alpha lock without sending 0x36 or 0x30\n");
            QObject *plusKey = win->findChild<QObject *>(QStringLiteral("plusKey"));
            QObject *mathKey = win->findChild<QObject *>(QStringLiteral("mathKey"));
            if (!plusKey || !mathKey
                || !QMetaObject::invokeMethod(plusKey, "clicked")) {
                std::fprintf(stderr, "ui-check: FAIL keypad click did not send the alpha-lock result\n");
                QCoreApplication::exit(30);
                return;
            }
            {
                QElapsedTimer wait;
                wait.start();
                while (wait.elapsed() < 500 && bridge.lastRemoteKey() != 0xCB) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                }
            }
            if (bridge.lastRemoteKey() != 0xCB || !ceKeypad->property("alphaLock").toBool()
                || !bridge.lastError().isEmpty()) {
                std::fprintf(stderr, "ui-check: FAIL alpha lock did not send the alpha result\n");
                QCoreApplication::exit(30);
                return;
            }
            if (!QMetaObject::invokeMethod(ceKeypad, "pressAlpha")) {
                std::fprintf(stderr, "ui-check: FAIL alpha lock was not cleared\n");
                QCoreApplication::exit(30);
                return;
            }
            QCoreApplication::processEvents();
            if (!QMetaObject::invokeMethod(ceKeypad, "pressSecond")
                || !QMetaObject::invokeMethod(plusKey, "clicked")) {
                std::fprintf(stderr, "ui-check: FAIL 2nd then a key was not clicked\n");
                QCoreApplication::exit(30);
                return;
            }
            {
                QElapsedTimer wait;
                wait.start();
                while (wait.elapsed() < 500 && bridge.lastRemoteKey() != 0x36) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                }
            }
            if (bridge.lastRemoteKey() != 0x36 || ceKeypad->property("secondHeld").toBool()
                || !bridge.lastError().isEmpty()) {
                std::fprintf(stderr, "ui-check: FAIL 2nd then a key did not send the 2nd result\n");
                QCoreApplication::exit(30);
                return;
            }
            if (!QMetaObject::invokeMethod(ceKeypad, "pressAlpha")
                || !QMetaObject::invokeMethod(mathKey, "clicked")) {
                std::fprintf(stderr, "ui-check: FAIL ALPHA then a key was not clicked\n");
                QCoreApplication::exit(30);
                return;
            }
            {
                QElapsedTimer wait;
                wait.start();
                while (wait.elapsed() < 500 && bridge.lastRemoteKey() != 0x9A) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                }
            }
            if (bridge.lastRemoteKey() != 0x9A || ceKeypad->property("alphaHeld").toBool()
                || !bridge.lastError().isEmpty()) {
                std::fprintf(stderr, "ui-check: FAIL ALPHA then a key did not send the alpha result\n");
                QCoreApplication::exit(30);
                return;
            }
            if (!QMetaObject::invokeMethod(mathKey, "clicked")) {
                std::fprintf(stderr, "ui-check: FAIL plain key click was not handled\n");
                QCoreApplication::exit(30);
                return;
            }
            {
                QElapsedTimer wait;
                wait.start();
                while (wait.elapsed() < 500 && bridge.lastRemoteKey() != 0x32) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                }
            }
            if (bridge.lastRemoteKey() != 0x32 || !bridge.lastError().isEmpty()) {
                std::fprintf(stderr, "ui-check: FAIL key after alpha did not return to the primary result\n");
                QCoreApplication::exit(30);
                return;
            }
            std::fprintf(stderr, "ui-check: 2nd and ALPHA sent the cooked result of the next key\n");
            const QImage keysImg = win->grabWindow();
            const QString keysOut = QDir::temp().filePath(QStringLiteral("webtlp-ui-check-keys.png"));
            if (!keysImg.save(keysOut)) {
                std::fprintf(stderr, "ui-check: failed to save %s\n", qPrintable(keysOut));
                QCoreApplication::exit(29);
                return;
            }
            std::fprintf(stderr, "ui-check: saved %s\n", qPrintable(keysOut));

            if (keysDialog) {
                QMetaObject::invokeMethod(keysDialog, "close");
                QCoreApplication::processEvents();
            }
            QObject *streamBtn = win->findChild<QObject *>(QStringLiteral("streamButton"));
            if (!streamBtn || !QMetaObject::invokeMethod(streamBtn, "clicked")) {
                std::fprintf(stderr, "ui-check: FAIL stream button missing\n");
                QCoreApplication::exit(31);
                return;
            }
            {
                QElapsedTimer wait;
                wait.start();
                while (wait.elapsed() < 2000 && !bridge.hasScreenFrame()) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                }
            }
            QObject *preview = win->findChild<QObject *>(QStringLiteral("screenPreview"));
            if (!bridge.screenStreaming() || !bridge.hasScreenFrame() || !preview
                || !preview->property("visible").toBool()) {
                std::fprintf(stderr, "ui-check: FAIL live screen preview missing\n");
                QCoreApplication::exit(31);
                return;
            }
            const int firstStreamFrame = bridge.screenFrameId();
            bridge.sendRemoteKey(0x02);
            {
                QElapsedTimer wait;
                wait.start();
                while (wait.elapsed() < 400 && bridge.lastRemoteKey() != 0x02) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                }
            }
            if (bridge.lastRemoteKey() != 0x02 || bridge.screenFrameId() != firstStreamFrame) {
                std::fprintf(stderr, "ui-check: FAIL key during preview did not go first\n");
                QCoreApplication::exit(31);
                return;
            }
            {
                QElapsedTimer wait;
                wait.start();
                while (wait.elapsed() < 5500 && bridge.screenFrameId() == firstStreamFrame) {
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                }
            }
            if (!bridge.screenStreaming() || bridge.screenFrameId() == firstStreamFrame) {
                std::fprintf(stderr, "ui-check: FAIL preview did not capture a later frame\n");
                QCoreApplication::exit(31);
                return;
            }
            std::fprintf(stderr, "ui-check: preview captured a later frame after the gap\n");
            const QImage streamImg = win->grabWindow();
            const QString streamOut = QDir::temp().filePath(QStringLiteral("webtlp-ui-check-stream.png"));
            if (!streamImg.save(streamOut)) {
                std::fprintf(stderr, "ui-check: failed to save %s\n", qPrintable(streamOut));
                QCoreApplication::exit(31);
                return;
            }
            std::fprintf(stderr, "ui-check: live screen preview visible\n");
            std::fprintf(stderr, "ui-check: saved %s\n", qPrintable(streamOut));
            bridge.stopScreenStream();
            if (bridge.screenStreaming() || !bridge.connected()) {
                std::fprintf(stderr, "ui-check: FAIL stop stream dropped the mock connection\n");
                QCoreApplication::exit(31);
                return;
            }

            std::printf("ui-check: ok\n");
            QCoreApplication::exit(0);
        });
    }

    return app.exec();
}
