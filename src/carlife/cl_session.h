/* cl_session.h: one CarLife session on an already accessory-mode phone.
 *
 * native_service has switched the phone with oneplus_native --switch-carlife; from here on this process owns it:
 * it attaches to the bulk endpoints, runs the handshake, and moves
 *   picture  -> annexb.fifo (nbt_decoder)
 *   sound    -> nbt::mediaout (io-amp input_stereo_1 over connection f6, as Android Auto's)
 *   keys     <- input.fifo (nbt_knob) as CarLife hard key codes
 *   state    -> /fs/ram3/nbt-aa-media, /fs/ram3/nbt-aa-nowplaying (what nbt_knob reads for its source switching and
 *               the instrument cluster's track list)
 *
 * The handshake never waits for the phone: every step has a deadline and the next one is sent when it runs out. The
 * phone answers the version negotiation only in a short window after its engine starts, so a head unit that waits
 * for the answer never gets one.
 */
#ifndef CL_SESSION_H
#define CL_SESSION_H

#include <stddef.h>
#include <stdint.h>

namespace cl {

struct Options {
    const char* fifo;     /* annexb.fifo for nbt_decoder; "" = no picture */
    const char* input;    /* input.fifo from nbt_knob; "" = no keys */
    const char* dump;     /* --dump FILE: the picture as it goes to the FIFO; 0 = none */
    const char* mediaOut; /* io-amp input for the phone's sound, e.g. "input_stereo_1"; "" = no sound */
    unsigned width, height, frameRate; /* what to ask the phone's encoder for */
    int knobInvert;       /* 1: a turn to the right moves up instead of down */
    int knobHorizontal;   /* 1: a turn moves left/right instead of up/down (the phone's launcher is a grid) */
    int featureConfig;    /* 1: answer the phone's 0x00010051 with CONNECT_TYPE=2; 0: say nothing */
};

/* Runs one session until the phone goes away, the link breaks or sessionStop() is called.
 * False when it could not be started, or when it ended because the link broke or the phone went silent. */
bool sessionRun(const Options& opt, unsigned bus, unsigned addr, unsigned vendor, unsigned product);

/* From a signal handler: asks a running session to end. */
void sessionStop();

} // namespace cl

#endif /* CL_SESSION_H */
