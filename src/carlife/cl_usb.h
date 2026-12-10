/* cl_usb.h: the QNX USB bulk layer of nbt_carlife.
 *
 * The phone is already in Android Open Accessory mode when nbt_carlife starts (native_service switched it with
 * oneplus_native --switch-carlife), so this only has to attach to 18d1:2d00 / 2d01, take interface 0 and move bytes
 * on its two bulk endpoints. The usbd calls and the order of the endpoint search follow oneplus_aoa.c, which is
 * proven on the car; what is new here is only the caller.
 */
#ifndef CL_USB_H
#define CL_USB_H

#include <stdint.h>
#include <sys/usbdi.h>

namespace cl {

struct Usb {
    struct usbd_connection* connection;
    struct usbd_device* device;
    struct usbd_pipe* in;    /* bulk IN  (0x81) */
    struct usbd_pipe* out;   /* bulk OUT (0x01) */
    struct usbd_urb* urb[2]; /* 0 = out, 1 = in */
    unsigned char* dma[2];
    unsigned bus, addr;
};

/* 1 when accessory_window has taken the stock USB drivers away from the phone, which is the precondition for
 * touching it at all (oneplus_aoa.c: window_active). */
bool windowActive();

/* Connects, waits for the one device at bus/addr with vendor/product, attaches, opens the bulk pipes.
 * product is 0x2d00 or 0x2d01. False leaves nothing open. */
bool usbOpen(Usb& u, unsigned bus, unsigned addr, unsigned vendor, unsigned product);

/* One bulk transfer. A read that times out aborts the pipe; when the abort cannot be confirmed the process ends at
 * once, because the DMA buffer may still be referenced by the USB callback (oneplus_aoa.c does the same).
 * *timedOut, when given, says whether a false return was a timeout (nothing came, the pipe is still usable) or a
 * real failure (the caller has to end the session). */
bool usbRead(Usb& u, void* buf, unsigned size, unsigned timeoutMs, unsigned& actual, bool* timedOut = 0);
bool usbWrite(Usb& u, const void* buf, unsigned size, unsigned timeoutMs, unsigned& actual, bool* timedOut = 0);

void usbClose(Usb& u);

} // namespace cl

#endif /* CL_USB_H */
