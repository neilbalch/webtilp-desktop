/*
 * LD_PRELOAD shim for stock libticables + TI-84 Plus CE DirectLink.
 *
 * 0.1.7: never USB-reset inside claim (reset re-enumerates the CE).
 * Detach a kernel driver if one is bound, retry claim, and log every
 * claim errno so a same-process double-open is visible in stderr.
 * 0.1.8: also log bulk OUT / IN submit so a silent handshake is visible.
 * tigl_find opens once for the product string and closes without claiming;
 * tigl_open then opens and claims. Two open logs per attach are expected.
 * Also swallow get_model/get_port(NULL) so tilibs packet-debug loggers
 * do not spam CRITICAL when a logger runs without a cable handle.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>

#include <libusb.h>

static int (*real_open)(libusb_device *, libusb_device_handle **);
static int (*real_set_configuration)(libusb_device_handle *, int);
static int (*real_claim_interface)(libusb_device_handle *, int);
static int (*real_bulk_transfer)(libusb_device_handle *, unsigned char, unsigned char *,
                                 int, int *, unsigned int);
static int (*real_submit_transfer)(struct libusb_transfer *);
static int (*real_get_model)(void *);
static int (*real_get_port)(void *);

static void resolve_reals(void)
{
    if (!real_open) {
        real_open = (int (*)(libusb_device *, libusb_device_handle **))dlsym(RTLD_NEXT, "libusb_open");
    }
    if (!real_set_configuration) {
        real_set_configuration = (int (*)(libusb_device_handle *, int))dlsym(RTLD_NEXT, "libusb_set_configuration");
    }
    if (!real_claim_interface) {
        real_claim_interface = (int (*)(libusb_device_handle *, int))dlsym(RTLD_NEXT, "libusb_claim_interface");
    }
    if (!real_bulk_transfer) {
        real_bulk_transfer = (int (*)(libusb_device_handle *, unsigned char, unsigned char *,
                                      int, int *, unsigned int))dlsym(RTLD_NEXT, "libusb_bulk_transfer");
    }
    if (!real_submit_transfer) {
        real_submit_transfer = (int (*)(struct libusb_transfer *))dlsym(RTLD_NEXT, "libusb_submit_transfer");
    }
    if (!real_get_model) {
        real_get_model = (int (*)(void *))dlsym(RTLD_NEXT, "ticables_get_model");
    }
    if (!real_get_port) {
        real_get_port = (int (*)(void *))dlsym(RTLD_NEXT, "ticables_get_port");
    }
}

static void log_handle(const char *what, libusb_device_handle *dev)
{
    libusb_device *raw = dev ? libusb_get_device(dev) : NULL;
    struct libusb_device_descriptor desc;
    int bus = -1;
    int addr = -1;
    int cfg = -1;

    if (raw) {
        bus = libusb_get_bus_number(raw);
        addr = libusb_get_device_address(raw);
        (void)libusb_get_device_descriptor(raw, &desc);
        (void)libusb_get_configuration(dev, &cfg);
        fprintf(stderr,
                "webtlp-usb-shim: %s %04x:%04x bus=%d addr=%d config=%d\n",
                what, desc.idVendor, desc.idProduct, bus, addr, cfg);
    } else {
        fprintf(stderr, "webtlp-usb-shim: %s (no device)\n", what);
    }
}

static void detach_all_interfaces(libusb_device_handle *dev)
{
    struct libusb_config_descriptor *cfg = NULL;
    int niface = 1;
    int i;

    if (libusb_get_active_config_descriptor(libusb_get_device(dev), &cfg) == 0 && cfg) {
        niface = cfg->bNumInterfaces > 0 ? cfg->bNumInterfaces : 1;
        libusb_free_config_descriptor(cfg);
    }
    for (i = 0; i < niface && i < 8; ++i) {
        int active = libusb_kernel_driver_active(dev, i);
        if (active == 1) {
            int dr = libusb_detach_kernel_driver(dev, i);
            fprintf(stderr, "webtlp-usb-shim: detach iface %d -> %s (%d)\n", i,
                    libusb_error_name(dr), dr);
        }
    }
}

__attribute__((constructor)) static void webtlp_usb_shim_init(void)
{
    resolve_reals();
    fprintf(stderr,
            "webtlp-usb-shim: active (0.2.1; log claim+bulk; detach+retry; no USB reset)\n");
    fflush(stderr);
}

int libusb_open(libusb_device *dev, libusb_device_handle **handle)
{
    int r;
    resolve_reals();
    if (!real_open) {
        return LIBUSB_ERROR_OTHER;
    }
    r = real_open(dev, handle);
    if (r == 0 && handle && *handle) {
        (void)libusb_set_auto_detach_kernel_driver(*handle, 1);
        log_handle("libusb_open ok", *handle);
    } else {
        fprintf(stderr, "webtlp-usb-shim: libusb_open -> %s (%d)\n",
                libusb_error_name(r), r);
    }
    fflush(stderr);
    return r;
}

int libusb_set_configuration(libusb_device_handle *dev, int configuration)
{
    int current = -1;
    int r;

    resolve_reals();
    if (!real_set_configuration) {
        return LIBUSB_ERROR_OTHER;
    }

    if (libusb_get_configuration(dev, &current) == 0 && current == configuration) {
        fprintf(stderr, "webtlp-usb-shim: set_configuration(%d) skipped (already active)\n",
                configuration);
        return 0;
    }

    /* After a USB reset the CE often reports config 0 — must set config 1. */
    detach_all_interfaces(dev);
    r = real_set_configuration(dev, configuration);
    if (r == 0) {
        fprintf(stderr, "webtlp-usb-shim: set_configuration(%d) ok (was %d)\n",
                configuration, current);
        return 0;
    }

    if (libusb_get_configuration(dev, &current) == 0 && current == configuration) {
        fprintf(stderr, "webtlp-usb-shim: set_configuration(%d) ignored (still active)\n",
                configuration);
        return 0;
    }

    fprintf(stderr, "webtlp-usb-shim: set_configuration(%d) -> %s (%d, current=%d)\n",
            configuration, libusb_error_name(r), r, current);
    return r;
}

int libusb_claim_interface(libusb_device_handle *dev, int interface_number)
{
    int r = LIBUSB_ERROR_BUSY;
    int attempt;
    int active = -1;
    int kdrv = 0;

    resolve_reals();
    if (!real_claim_interface) {
        return LIBUSB_ERROR_OTHER;
    }

    (void)libusb_get_configuration(dev, &active);
    kdrv = libusb_kernel_driver_active(dev, interface_number);
    log_handle("claim begin", dev);
    fprintf(stderr,
            "webtlp-usb-shim: claim iface %d config=%d kernel_driver=%d\n",
            interface_number, active, kdrv);

    if (active != 1 && real_set_configuration) {
        detach_all_interfaces(dev);
        (void)real_set_configuration(dev, 1);
        (void)libusb_get_configuration(dev, &active);
    }

    for (attempt = 0; attempt < 20; ++attempt) {
        detach_all_interfaces(dev);
        r = real_claim_interface(dev, interface_number);
        if (r == 0) {
            fprintf(stderr,
                    "webtlp-usb-shim: claim iface %d -> LIBUSB_SUCCESS (0) after %d retries (config=%d)\n",
                    interface_number, attempt, active);
            fflush(stderr);
            return 0;
        }
        fprintf(stderr,
                "webtlp-usb-shim: claim iface %d attempt %d -> %s (%d)\n",
                interface_number, attempt + 1, libusb_error_name(r), r);
        fflush(stderr);
        if (r != LIBUSB_ERROR_BUSY && r != LIBUSB_ERROR_ACCESS) {
            break;
        }
        usleep(100000);
    }

    fprintf(stderr,
            "webtlp-usb-shim: claim iface %d -> %s (%d) after retries (active_config=%d); not resetting\n",
            interface_number, libusb_error_name(r), r, active);
    fflush(stderr);
    return r;
}

int libusb_bulk_transfer(libusb_device_handle *dev, unsigned char endpoint,
                         unsigned char *data, int length, int *transferred,
                         unsigned int timeout)
{
    int r;
    int actual = 0;

    resolve_reals();
    if (!real_bulk_transfer) {
        return LIBUSB_ERROR_OTHER;
    }
    r = real_bulk_transfer(dev, endpoint, data, length, transferred ? transferred : &actual, timeout);
    fprintf(stderr,
            "webtlp-usb-shim: bulk %s ep=0x%02x len=%d actual=%d timeout=%u -> %s (%d)\n",
            (endpoint & LIBUSB_ENDPOINT_IN) ? "IN" : "OUT",
            endpoint, length, transferred ? *transferred : actual, timeout,
            r == 0 ? "LIBUSB_SUCCESS" : libusb_error_name(r), r);
    fflush(stderr);
    return r;
}

int libusb_submit_transfer(struct libusb_transfer *transfer)
{
    int r;

    resolve_reals();
    if (!real_submit_transfer) {
        return LIBUSB_ERROR_OTHER;
    }
    r = real_submit_transfer(transfer);
    if (transfer) {
        fprintf(stderr,
                "webtlp-usb-shim: submit %s ep=0x%02x len=%d timeout=%u -> %s (%d)\n",
                (transfer->endpoint & LIBUSB_ENDPOINT_IN) ? "IN" : "OUT",
                transfer->endpoint, transfer->length, transfer->timeout,
                r == 0 ? "LIBUSB_SUCCESS" : libusb_error_name(r), r);
        fflush(stderr);
    }
    return r;
}

/* tilibs PKT_DEBUG / event loggers call these even when getenv is unset,
 * and ticalcs log helpers pass cable_get() which can be NULL. */
int ticables_get_model(void *handle)
{
    resolve_reals();
    if (!handle) {
        return 0;
    }
    if (!real_get_model) {
        return 0;
    }
    return real_get_model(handle);
}

int ticables_get_port(void *handle)
{
    resolve_reals();
    if (!handle) {
        return 0;
    }
    if (!real_get_port) {
        return 0;
    }
    return real_get_port(handle);
}
