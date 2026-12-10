/* cl_usb.cpp: the QNX USB bulk layer of nbt_carlife (see cl_usb.h). */
#include "cl_usb.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace cl {

/* ---- the one device we wait for ------------------------------------------------------------------------------------ */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static usbd_device_instance_t g_selected;
static unsigned g_targetBus, g_targetAddr, g_targetVendor, g_targetProduct;
static unsigned g_found, g_gone;

static void inserted(struct usbd_connection* c, usbd_device_instance_t* d)
{
    (void)c;
    if (d->path != g_targetBus || d->devno != g_targetAddr || d->ident.vendor != g_targetVendor ||
        d->ident.device != g_targetProduct || d->iface != 0)
        return;
    pthread_mutex_lock(&g_lock);
    g_selected = *d;
    ++g_found;
    pthread_mutex_unlock(&g_lock);
}

static void removed(struct usbd_connection* c, usbd_device_instance_t* d)
{
    (void)c;
    pthread_mutex_lock(&g_lock);
    if (g_found && d->path == g_selected.path && d->devno == g_selected.devno &&
        d->generation == g_selected.generation)
        g_gone = 1;
    pthread_mutex_unlock(&g_lock);
}

bool windowActive()
{
    /* The six paths accessory_window covers (accessory_window.c, vehicle_paths): as long as one of the stock drivers
     * can still be opened, the phone is not ours and must not be touched. */
    static const char* const paths[] = {
        "/opt/mm/bin/aoap-switch", "/fs/sda0/opt/mm/bin/aoap-switch",
        "/opt/mm/bin/devc-serusb-aoap", "/fs/sda0/opt/mm/bin/devc-serusb-aoap",
        "/opt/mm/lib/iofs-pfs.so", "/fs/sda0/opt/mm/lib/iofs-pfs.so",
    };
    if (geteuid() != 0)
        return false;
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        const int fd = open(paths[i], O_RDONLY);
        if (fd >= 0) {
            close(fd);
            return false;
        }
        /* EACCES: accessory_window covers it. ENOENT: this head unit has no such driver, so it cannot take the phone
         * (car 2026-12-06: an NBT without aoap-switch / devc-serusb-aoap). io-fs-media is not in the list: accessory_window
         * stopped covering it on 2026-11-12 (Bluetooth audio), as oneplus_aoa.c says; the MTP module it loads is. */
        if (errno != EACCES && errno != ENOENT)
            return false;
    }
    return true;
}

bool usbOpen(Usb& u, unsigned bus, unsigned addr, unsigned vendor, unsigned product)
{
    usbd_connect_parm_t params;
    usbd_funcs_t callbacks;
    usbd_device_ident_t ident;
    usbd_device_instance_t instance;
    struct usbd_desc_node* iface = NULL;
    struct usbd_desc_node* ep = NULL;
    usbd_descriptors_t* ed;
    usbd_descriptors_t* bin = NULL;
    usbd_descriptors_t* bout = NULL;
    unsigned matches, goneAlready;
    int rc;

    memset(&u, 0, sizeof(u));
    u.bus = bus;
    u.addr = addr;

    g_targetBus = bus;
    g_targetAddr = addr;
    g_targetVendor = vendor;
    g_targetProduct = product;
    g_found = g_gone = 0;

    memset(&params, 0, sizeof(params));
    memset(&callbacks, 0, sizeof(callbacks));
    ident.vendor = vendor;
    ident.device = product;
    ident.dclass = ident.subclass = ident.protocol = USBD_CONNECT_WILDCARD;
    callbacks.nentries = _USBDI_NFUNCS;
    callbacks.insertion = inserted;
    callbacks.removal = removed;
    params.vusb = USB_VERSION;
    params.vusbd = USBD_VERSION;
    params.ident = &ident;
    params.funcs = &callbacks;
    params.connect_wait = 1;
    rc = usbd_connect(&params, &u.connection);
    if (rc != EOK) {
        printf("CL_USB_CONNECT_FAILED code=%d\n", rc);
        u.connection = NULL;
        return false;
    }
    sleep(1);
    pthread_mutex_lock(&g_lock);
    matches = g_found;
    goneAlready = g_gone;
    instance = g_selected;
    pthread_mutex_unlock(&g_lock);
    if (matches != 1 || goneAlready) {
        printf("CL_USB_TARGET_REFUSED matches=%u removed=%u expected=%04x:%04x bus=%u device=%u\n", matches,
               goneAlready, vendor, product, bus, addr);
        usbClose(u);
        return false;
    }
    rc = usbd_attach(u.connection, &instance, 0, &u.device);
    if (rc != EOK) {
        printf("CL_USB_ATTACH_FAILED code=%d\n", rc);
        u.device = NULL;
        usbClose(u);
        return false;
    }

    /* Interface 0 is the accessory function (interface 1 is ADB when the phone has USB debugging on, and is left
     * alone). Its two bulk endpoints are the whole transport: every CarLife channel is multiplexed over them. */
    if (!usbd_interface_descriptor(u.device, instance.config, instance.iface, instance.alternate, &iface)) {
        printf("CL_USB_NO_INTERFACE\n");
        usbClose(u);
        return false;
    }
    for (int i = 0; (ed = usbd_parse_descriptors(u.device, iface, USB_DESC_ENDPOINT, i, &ep)); ++i) {
        if ((ed->endpoint.bmAttributes & 3) != USB_ATTRIB_BULK)
            continue;
        if (ed->endpoint.bEndpointAddress & USB_ENDPOINT_IN)
            bin = ed;
        else
            bout = ed;
    }
    if (!bin || !bout) {
        printf("CL_USB_NO_BULK_ENDPOINTS\n");
        usbClose(u);
        return false;
    }
    if (usbd_open_pipe(u.device, bin, &u.in) != EOK) {
        printf("CL_USB_OPEN_IN_FAILED\n");
        u.in = NULL;
        usbClose(u);
        return false;
    }
    if (usbd_open_pipe(u.device, bout, &u.out) != EOK) {
        printf("CL_USB_OPEN_OUT_FAILED\n");
        u.out = NULL;
        usbClose(u);
        return false;
    }
    for (int i = 0; i < 2; ++i) {
        u.urb[i] = usbd_alloc_urb(NULL);
        u.dma[i] = (unsigned char*)usbd_alloc(65536);
        if (!u.urb[i] || !u.dma[i]) {
            printf("CL_USB_ALLOC_FAILED\n");
            usbClose(u);
            return false;
        }
    }
    printf("CL_USB_OPEN %04x:%04x bus=%u device=%u bulk in=%02x out=%02x\n", vendor, product, bus, addr,
           bin->endpoint.bEndpointAddress, bout->endpoint.bEndpointAddress);
    return true;
}

/* ---- one transfer -------------------------------------------------------------------------------------------------- */
struct Completion {
    pthread_mutex_t mutex;
    pthread_cond_t condition;
    int done;
    _Uint32t status, actual;
};

static void completed(struct usbd_urb* urb, struct usbd_pipe* pipe, void* context)
{
    (void)pipe;
    Completion* c = (Completion*)context;
    pthread_mutex_lock(&c->mutex);
    usbd_urb_status(urb, &c->status, &c->actual);
    c->done = 1;
    pthread_cond_signal(&c->condition);
    pthread_mutex_unlock(&c->mutex);
}

static bool awaitCompletion(Completion* c, unsigned milliseconds)
{
    struct timespec deadline;
    int rc = 0, done;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += milliseconds / 1000;
    deadline.tv_nsec += (long)(milliseconds % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&c->mutex);
    while (!c->done && (!rc || rc == EINTR))
        rc = pthread_cond_timedwait(&c->condition, &c->mutex, &deadline);
    done = c->done;
    pthread_mutex_unlock(&c->mutex);
    return done != 0;
}

static bool transfer(Usb& u, int input, unsigned char* data, unsigned size, unsigned timeoutMs, unsigned& actual,
                     bool* timedOut)
{
    Completion c;
    int rc;
    if (timedOut)
        *timedOut = false;
    if (size == 0 || size > 65536)
        return false;
    memset(&c, 0, sizeof(c));
    pthread_mutex_init(&c.mutex, NULL);
    pthread_cond_init(&c.condition, NULL);
    if (!input)
        memcpy(u.dma[0], data, size);
    rc = usbd_setup_bulk(u.urb[input], input ? URB_DIR_IN | URB_SHORT_XFER_OK : URB_DIR_OUT, u.dma[input], size);
    if (rc == EOK)
        rc = usbd_io(u.urb[input], input ? u.in : u.out, completed, &c, timeoutMs);
    if (rc == EOK && !awaitCompletion(&c, timeoutMs + 1000)) {
        puts("CL_USB_CALLBACK_TIMEOUT_ABORTING_NO_RETRY");
        usbd_abort_pipe(input ? u.in : u.out);
        if (!awaitCompletion(&c, 1000)) {
            /* Do not free buffers / URBs that the USB callback may still reference. */
            puts("CL_USB_ABORT_UNCONFIRMED_EXITING_NO_RETRY");
            _exit(6);
        }
        rc = ETIMEDOUT;
    }
    const uint32_t urbStatus = c.status & USBD_URB_STATUS_MASK;
    /* Nothing came in time: the USB stack says so in the URB status, not in rc. usbd_io() returns EOK and the callback
     * fires with USBD_STATUS_TIMEOUT (car 2026-12-06: status=06000000 = TIMEOUT | CMP_ERR, 0 bytes, no USB error in
     * the low 24 bits) while the phone is alive and waiting for the next handshake step. Only a wait on our own
     * condition variable used to set *timedOut, so cl_link.cpp took this for a broken link and ended the session. */
    const bool usbTimedOut = (urbStatus & USBD_STATUS_TIMEOUT) != 0;
    if (timedOut && (rc == ETIMEDOUT || usbTimedOut))
        *timedOut = true;
    actual = c.actual;
    const bool ok = rc == EOK && urbStatus == USBD_STATUS_CMP && c.actual <= size;
    if (ok && input)
        memcpy(data, u.dma[1], c.actual);
    pthread_cond_destroy(&c.condition);
    pthread_mutex_destroy(&c.mutex);
    if (!ok) {
        /* A read timeout is the normal case between two messages (the phone sends a heartbeat every second, this
         * reads every 500 ms): the first five and then every 200th are logged. Only the read loop calls transfer()
         * with input = 1, so the counter needs no lock. Anything else is always logged. */
        static unsigned readTimeouts;
        const bool quiet = input && usbTimedOut && ++readTimeouts > 5 && readTimeouts % 200 != 0;
        if (!quiet)
            printf("CL_USB_%s_FAILED rc=%d status=%08x bytes=%u%s\n", input ? "IN" : "OUT", rc, (unsigned)c.status,
                   (unsigned)c.actual, usbTimedOut ? " (timeout, the link is still up)" : "");
    }
    return ok;
}

bool usbRead(Usb& u, void* buf, unsigned size, unsigned timeoutMs, unsigned& actual, bool* timedOut)
{
    return transfer(u, 1, (unsigned char*)buf, size, timeoutMs, actual, timedOut);
}

bool usbWrite(Usb& u, const void* buf, unsigned size, unsigned timeoutMs, unsigned& actual, bool* timedOut)
{
    return transfer(u, 0, (unsigned char*)buf, size, timeoutMs, actual, timedOut);
}

void usbClose(Usb& u)
{
    for (int i = 0; i < 2; ++i) {
        if (u.urb[i]) {
            usbd_free_urb(u.urb[i]);
            u.urb[i] = NULL;
        }
        if (u.dma[i]) {
            usbd_free(u.dma[i]);
            u.dma[i] = NULL;
        }
    }
    if (u.in) {
        usbd_close_pipe(u.in);
        u.in = NULL;
    }
    if (u.out) {
        usbd_close_pipe(u.out);
        u.out = NULL;
    }
    if (u.device) {
        usbd_detach(u.device);
        u.device = NULL;
    }
    if (u.connection) {
        usbd_disconnect(u.connection);
        u.connection = NULL;
    }
}

} // namespace cl
