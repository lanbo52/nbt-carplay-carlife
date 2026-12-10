/* cl_video.h: CarLife's H.264 into nbt_decoder's annexb.fifo.
 *
 * The phone sends one VIDEO_DATA message per picture (the 2018 library hands the bytes over untouched, so the framing
 * is whatever the phone's encoder produced). This module turns that into what nbt_decoder wants and what
 * oneplus_native / nbt_carplay already write:
 *   - every NAL unit gets a 4 byte start code,
 *   - SPS and PPS are kept and written again in front of every key frame,
 *   - every access unit ends with an AUD (00 00 00 01 09 F0).
 *
 * Two things a first implementation gets wrong:
 *   - Cutting access units at every slice. An IDR picture is often several slices; cut between them and the decoder
 *     shows a broken or green picture. The cut is made where a VCL NAL unit has first_mb_in_slice == 0, or where a
 *     parameter / SEI / AUD NAL unit follows a slice.
 *   - Writing a picture that starts in the middle of a frame (a continuation slice on its own). It is dropped and
 *     counted instead: a broken reference chain costs more than a missing frame.
 *
 * One message is taken to be one picture. If a phone ever splits a picture over two messages, the second one arrives
 * as a continuation slice and is dropped: the log line CL_VIDEO_CONTINUATION_DROPPED and the counter say so, and the
 * fix is to hold the first message back until its last slice is known to be complete.
 *
 * The NAL and access unit parts are pure functions (no I/O), so cl_selftest.cpp can check them without a car.
 */
#ifndef CL_VIDEO_H
#define CL_VIDEO_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace cl {

/* More than this in one message is not a picture: the tail is dropped and counted. */
#define CL_MAX_NALS 96
#define CL_MAX_UNITS 32

/* ---- NAL units --------------------------------------------------------------------------------------------------- */

enum {
    NAL_SLICE = 1, /* non-IDR slice */
    NAL_IDR = 5,   /* IDR slice: the key frame */
    NAL_SEI = 6,
    NAL_SPS = 7,
    NAL_PPS = 8,
    NAL_AUD = 9,
};

struct Nal {
    const uint8_t* p; /* points into the caller's buffer */
    size_t n;
};

/* Splits one message body into its NAL units. Accepts Annex B (start codes) and length-prefixed (1, 2 or 4 byte
 * lengths, big endian), because the library does not say which one the phone uses.
 * Returns the number of NAL units stored in out (never more than cap), 0 when the body could not be read as either.
 * *lengthPrefixed, when given, says which form was recognised. */
unsigned videoFindNals(const uint8_t* data, size_t size, Nal* out, unsigned cap, bool* lengthPrefixed = 0);

/* first_mb_in_slice of a VCL NAL unit: the first ue(v) of the slice header, right after the NAL header byte.
 * Returns -1 when it cannot be read (too short, or a value that does not fit). */
long videoFirstMbInSlice(const uint8_t* nal, size_t size);

/* ---- access units ------------------------------------------------------------------------------------------------ */

struct AccessUnit {
    unsigned first; /* index of its first NAL unit in the caller's array */
    unsigned count;
    bool key; /* contains an IDR slice */
};

/* Groups NAL units into access units. Returns the number of access units stored in out (never more than cap); when
 * there are more than cap, the rest is dropped and *dropped (when given) says how many.
 * A slice is cut from the one before it only when it starts at macroblock 0 (first_mb_in_slice == 0); *unknownFirstMb,
 * when given, counts the slices whose first_mb_in_slice could not be read, which stay in the picture they follow.
 * A continuation slice that arrives without the slice it belongs to becomes an access unit of its own; the caller
 * drops it (videoFeed does). */
unsigned videoAccessUnits(const Nal* nals, unsigned count, AccessUnit* out, unsigned cap, unsigned* dropped = 0,
                          unsigned* unknownFirstMb = 0);

/* ---- the writer -------------------------------------------------------------------------------------------------- */

struct Video {
    /* output */
    char fifoPath[192];
    int fifo;             /* -1 while closed */
    long long fifoRetryAt;
    FILE* dump;           /* --dump FILE: the same bytes, for ffplay */

    /* the stream */
    uint8_t sps[8192];    /* the last SPS and PPS, without a start code */
    size_t spsLen;
    uint8_t pps[8192];
    size_t ppsLen;
    bool waitKey;         /* drop everything until the next key frame */
    bool hidden;          /* the page is not on screen: nothing is written */
    long long hiddenSince, hiddenCheck;
    bool warnedNoParams, warnedContinuation, warnedUnknownFirstMb;

    /* counters, for the log */
    unsigned long long messages, nals, units, frames, keyFrames, dropped, continuations, badNals, bytes;
    long long lastFrameMs, lastKeyAskMs, firstFrameMs;
};

void videoInit(Video& v);
void videoClose(Video& v);

/* fifoPath may be empty (nothing is written, the dump still is); dumpPath may be 0. */
bool videoOpen(Video& v, const char* fifoPath, const char* dumpPath);

/* A new stream (the phone reconnected, or the encoder was reset): forget the parameters and wait for a key frame. */
void videoReset(Video& v);

/* One VIDEO_DATA body. Returns true when at least one access unit went to the output.
 * nowMs is a monotonic millisecond clock; it drives the "no picture for 3 s" and the page-hidden checks. */
bool videoFeed(Video& v, const uint8_t* data, size_t size, long long nowMs);

/* True when a key frame should be asked for: no picture for 3 s, or still waiting for the first key frame of a
 * stream (then every second). The caller sends CL_MSG_VIDEO_ENCODER_RESET and calls videoKeyFrameAsked(). */
bool videoPollKeyFrame(Video& v, long long nowMs);
void videoKeyFrameAsked(Video& v, long long nowMs);

} // namespace cl

#endif /* CL_VIDEO_H */
