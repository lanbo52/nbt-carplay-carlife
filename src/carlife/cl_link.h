/* cl_link.h: CarLife's framing over the one bulk pair.
 *
 * Every message of every channel, in both directions, is preceded by an 8 byte outer header (USB / AOA only):
 *     channel u32BE, innerLength u32BE      innerLength counts the inner header plus the body
 * followed by the inner message:
 *     CMD (1) and CTRL (6):  bodyLength u16BE, reserved u16BE, type u32BE, body
 *     every other channel:   bodyLength u32BE, timestamp u32BE, type u32BE, body
 *
 * Two things a first implementation gets wrong, both observed on a real phone:
 *   - the outer header and the inner message have to go out as two separate bulk OUT transfers. Sent together the
 *     write reports success and the phone then answers nothing for 15 s.
 *   - one bulk IN read is not one CarLife frame. A frame spans several reads and several frames can share one read,
 *     so the reader accumulates and only then cuts.
 */
#ifndef CL_LINK_H
#define CL_LINK_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "cl_usb.h"

namespace cl {

/* Why the last linkRecv() returned false. A timeout is normal (the phone is quiet between frames, the caller polls
 * its timers); anything else ends the session. */
enum { LINK_OK = 0, LINK_TIMEOUT = 1, LINK_BROKEN = 2 };

struct Message {
    uint32_t channel;
    uint32_t type;
    uint32_t timestamp;    /* 0 on CMD and CTRL, where the field is reserved */
    const uint8_t* body;   /* points into the link's receive buffer: valid until the next linkRecv */
    size_t size;
};

struct Link {
    Usb* usb;
    uint8_t* rx;           /* accumulation buffer */
    size_t rxCap;
    size_t rxLen;
    size_t rxPos;          /* start of the message being assembled */
    pthread_mutex_t tx;    /* the outer header and the inner message must never interleave with another sender */
    unsigned readTimeoutMs;
    int status;            /* LINK_* */
    unsigned long long frames, bytes, shortReads, refused;
};

bool linkInit(Link& l, Usb& usb, unsigned readTimeoutMs);
void linkFree(Link& l);

/* Sends one message. Returns false when the phone went away or a write failed; the session then ends. */
bool linkSend(Link& l, uint32_t channel, uint32_t type, const void* body, size_t size, uint32_t timestamp = 0);

/* Waits for the next complete message. False on a USB error, a timeout with nothing buffered, or a frame that does
 * not add up (the frame is dropped and counted, and the next call goes on); l.status says which. */
bool linkRecv(Link& l, Message& m);

} // namespace cl

#endif /* CL_LINK_H */
