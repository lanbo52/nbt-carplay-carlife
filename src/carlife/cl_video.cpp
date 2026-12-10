/* cl_video.cpp: CarLife's H.264 into nbt_decoder's annexb.fifo (see cl_video.h). */
#include "cl_video.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace cl {

static const uint8_t kStartCode[4] = {0, 0, 0, 1};
static const uint8_t kAud[6] = {0, 0, 0, 1, 0x09, 0xf0};
/* "no key frame has been asked for yet": far enough back that the first poll asks at once, whatever the clock says.
 * Zero would not do: a monotonic clock that has only just started would answer "not yet". */
static const long long kNeverAsked = -1000;

static inline bool isVcl(unsigned type)
{
    return type >= 1 && type <= 5; /* slices of every kind, and nothing else */
}

static inline unsigned nalType(const Nal& n)
{
    return n.n ? (unsigned)(n.p[0] & 0x1f) : 0u;
}

/* ---- NAL units --------------------------------------------------------------------------------------------------- */

/* Finds the next start code at or after from. *end is where the NAL unit before it ends: the first zero of the run,
 * so trailing zeros stay out of the payload (they are trailing_zero_8bits, not RBSP). *next is where the payload of
 * the following NAL unit begins. */
static bool nextStartCode(const uint8_t* p, size_t n, size_t from, size_t& end, size_t& next)
{
    for (size_t i = from; i + 2 < n; ++i) {
        if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) {
            size_t s = i;
            while (s > 0 && p[s - 1] == 0)
                --s;
            if (s < from)
                s = from; /* never cut into the payload we started from */
            end = s;
            next = i + 3;
            return true;
        }
    }
    return false;
}

/* Length-prefixed NAL units (avcC style): nalLenSize bytes of big endian length, then the NAL unit.
 * Every NAL header byte is checked, and the lengths have to add up to exactly the body, so a body that only looks
 * like this is rejected instead of producing garbage. */
static bool lengthPrefixed(const uint8_t* d, size_t n, unsigned nalLenSize, Nal* out, unsigned cap, unsigned& count)
{
    size_t at = 0;
    count = 0;
    while (at + nalLenSize <= n) {
        size_t len = 0;
        for (unsigned i = 0; i < nalLenSize; ++i)
            len = (len << 8) | d[at + i];
        at += nalLenSize;
        if (len < 2 || at + len > n)
            return false; /* a NAL unit is a header byte plus an RBSP, so one byte is never one */
        if (d[at] & 0x80)
            return false; /* forbidden_zero_bit */
        const unsigned type = d[at] & 0x1f;
        if (type < 1 || type > 20)
            return false; /* 0 and 21..31 are not NAL units a decoder can place */
        if (count < cap) {
            out[count].p = d + at;
            out[count].n = len;
        }
        ++count;
        at += len;
    }
    return at == n && count > 0;
}

unsigned videoFindNals(const uint8_t* data, size_t size, Nal* out, unsigned cap, bool* lengthPrefixedFlag)
{
    if (lengthPrefixedFlag)
        *lengthPrefixedFlag = false;
    if (!data || size < 2 || !out || !cap)
        return 0;

    /* Length-prefixed first. A 4 byte big endian length between 256 and 511 contains the bytes 00 00 01, so scanning
     * for a start code finds one inside the length field and cuts the body into nonsense; the tiling check below is
     * the stronger of the two tests, so it has to go first. An Annex B body fails it at once: 00 00 00 01 reads as a
     * length of 1, which is not a NAL unit, and 00 00 01 nn reads as nn * 256 + something, whose next four bytes are
     * payload and therefore a length far past the end of the body. */
    for (unsigned nalLenSize = 4; nalLenSize >= 1; --nalLenSize) {
        unsigned count = 0;
        if (lengthPrefixed(data, size, nalLenSize, out, cap, count)) {
            if (lengthPrefixedFlag)
                *lengthPrefixedFlag = true;
            return count < cap ? count : cap;
        }
    }

    /* Annex B: a start code near the beginning (leading_zero_8bits before it are skipped). */
    size_t end = 0, next = 0;
    if (nextStartCode(data, size, 0, end, next) && next <= 32) {
        unsigned count = 0;
        size_t at = next;
        while (at < size) {
            size_t stop = size, after = 0;
            const bool more = nextStartCode(data, size, at, stop, after);
            if (stop > at && count < cap) { /* a start code with nothing after it is padding, not a NAL unit */
                out[count].p = data + at;
                out[count].n = stop - at;
                ++count;
            }
            if (!more)
                break;
            at = after;
        }
        if (count)
            return count;
    }

    /* Neither, but the first byte is a plausible NAL header: the whole body is one NAL unit without a start code. */
    if (!(data[0] & 0x80) && (data[0] & 0x1f) >= 1 && (data[0] & 0x1f) <= 20) {
        out[0].p = data;
        out[0].n = size;
        return 1;
    }
    return 0;
}

long videoFirstMbInSlice(const uint8_t* nal, size_t size)
{
    if (!nal || size < 2)
        return -1;
    /* The first bytes of the RBSP: emulation prevention bytes (00 00 03) are not part of it. One ue(v) needs a handful
     * of bytes, so a short prefix is enough. */
    uint8_t rbsp[24];
    size_t n = 0;
    unsigned zeros = 0;
    for (size_t i = 1; i < size && n < sizeof(rbsp); ++i) {
        const uint8_t b = nal[i];
        if (zeros >= 2 && b == 3) {
            zeros = 0;
            continue;
        }
        rbsp[n++] = b;
        zeros = b == 0 ? zeros + 1 : 0;
    }
    if (!n)
        return -1;

    const size_t total = n * 8;
    size_t bit = 0;
    unsigned leading = 0;
    while (bit < total && !((rbsp[bit >> 3] >> (7 - (bit & 7))) & 1)) {
        ++bit;
        ++leading;
    }
    if (bit >= total || leading > 24)
        return -1; /* no terminating 1, or a value that cannot be a macroblock number */
    ++bit;         /* the 1 that ends the leading zeros */
    unsigned long value = 1;
    for (unsigned i = 0; i < leading; ++i) {
        if (bit >= total)
            return -1;
        value = (value << 1) | (unsigned long)((rbsp[bit >> 3] >> (7 - (bit & 7))) & 1);
        ++bit;
    }
    return (long)(value - 1);
}

/* ---- access units ------------------------------------------------------------------------------------------------ */

static bool unitIsKey(const Nal* nals, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (nalType(nals[i]) == NAL_IDR)
            return true;
    return false;
}

unsigned videoAccessUnits(const Nal* nals, unsigned count, AccessUnit* out, unsigned cap, unsigned* dropped,
                          unsigned* unknownFirstMb)
{
    if (dropped)
        *dropped = 0;
    if (unknownFirstMb)
        *unknownFirstMb = 0;
    if (!nals || !count || !out || !cap)
        return 0;

    unsigned units = 0, start = 0;
    bool haveVcl = false; /* the unit being built already has a slice */

    for (unsigned i = 0; i < count; ++i) {
        const unsigned type = nalType(nals[i]);
        const bool vcl = isVcl(type);
        bool boundary;
        if (i == start)
            boundary = false;
        else if (type == NAL_AUD)
            boundary = true; /* an AUD always opens a picture */
        else if (!vcl)
            boundary = haveVcl; /* parameters / SEI after a slice belong to the next picture */
        else if (!haveVcl)
            boundary = false;
        else {
            /* A slice after a slice: a new picture only when it starts at macroblock 0. A picture is often several
             * slices (libx264 with slices=4 gives seven for 1280x480), and cutting between them is what turns a
             * picture green. When first_mb_in_slice cannot be read at all (-1) the slice is kept in this picture:
             * breaking every multi-slice frame is worse than merging two pictures that arrive in one message, and
             * the caller sees it in *unknownFirstMb. */
            const long fmb = videoFirstMbInSlice(nals[i].p, nals[i].n);
            if (fmb < 0 && unknownFirstMb)
                ++*unknownFirstMb;
            boundary = fmb == 0;
        }

        if (boundary) {
            if (units < cap) {
                out[units].first = start;
                out[units].count = i - start;
                out[units].key = unitIsKey(nals + start, i - start);
                ++units;
            } else if (dropped)
                ++*dropped;
            start = i;
            haveVcl = false;
        }
        if (vcl)
            haveVcl = true;
    }

    if (start < count) {
        if (units < cap) {
            out[units].first = start;
            out[units].count = count - start;
            out[units].key = unitIsKey(nals + start, count - start);
            ++units;
        } else if (dropped)
            ++*dropped;
    }
    return units;
}

/* ---- the writer -------------------------------------------------------------------------------------------------- */

void videoInit(Video& v)
{
    memset(&v, 0, sizeof(v));
    v.fifo = -1;
}

void videoClose(Video& v)
{
    if (v.fifo >= 0) {
        /* closing lets nbt_decoder see the end of this stream and wait for the next writer */
        close(v.fifo);
        v.fifo = -1;
    }
    if (v.dump) {
        fclose(v.dump);
        v.dump = 0;
    }
}

bool videoOpen(Video& v, const char* fifoPath, const char* dumpPath)
{
    v.fifoPath[0] = 0;
    if (fifoPath && fifoPath[0])
        snprintf(v.fifoPath, sizeof(v.fifoPath), "%s", fifoPath);
    if (dumpPath && dumpPath[0]) {
        v.dump = fopen(dumpPath, "wb");
        if (!v.dump) {
            printf("CL_VIDEO_DUMP_FAILED %s: %s\n", dumpPath, strerror(errno));
            return false;
        }
    }
    return true;
}

void videoReset(Video& v)
{
    v.spsLen = v.ppsLen = 0;
    v.waitKey = true;
    v.lastKeyAskMs = kNeverAsked; /* ask for a key frame at once */
    v.firstFrameMs = 0;
}

static void writeOut(Video& v, const uint8_t* b, size_t n)
{
    if (v.dump)
        fwrite(b, 1, n, v.dump);
    if (v.fifo < 0)
        return;
    while (n) {
        const ssize_t w = write(v.fifo, b, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            printf("CL_VIDEO_FIFO_LOST %s: %s (the decoder went away)\n", v.fifoPath, strerror(errno));
            close(v.fifo);
            v.fifo = -1;
            v.fifoRetryAt = 0;
            v.waitKey = true; /* a decoder that comes back needs a key frame */
            return;
        }
        b += w;
        n -= (size_t)w;
    }
}

/* Opens the FIFO when the decoder reads it. Not blocking: while nobody reads, frames are dropped and the open is
 * retried every second (nbt_decoder starts late, and a blocked writer would stall the USB reads). */
static bool ensureFifo(Video& v, long long nowMs)
{
    if (!v.fifoPath[0])
        return true; /* dump only */
    if (v.fifo >= 0)
        return true;
    if (v.fifoRetryAt && nowMs < v.fifoRetryAt)
        return false;
    v.fifo = open(v.fifoPath, O_WRONLY | O_NONBLOCK);
    if (v.fifo < 0) {
        if (!v.fifoRetryAt)
            printf("CL_VIDEO_FIFO_WAIT %s: %s (frames dropped until the decoder reads it)\n", v.fifoPath,
                   strerror(errno));
        v.fifoRetryAt = nowMs + 1000;
        return false;
    }
    fcntl(v.fifo, F_SETFL, fcntl(v.fifo, F_GETFL) & ~O_NONBLOCK);
    v.fifoRetryAt = 0;
    printf("CL_VIDEO_FIFO_OPEN %s\n", v.fifoPath);
    /* a decoder that came late: the parameters now, and a key frame to start with */
    if (v.spsLen) {
        writeOut(v, kStartCode, sizeof(kStartCode));
        writeOut(v, v.sps, v.spsLen);
    }
    if (v.ppsLen) {
        writeOut(v, kStartCode, sizeof(kStartCode));
        writeOut(v, v.pps, v.ppsLen);
    }
    v.waitKey = true;
    v.lastKeyAskMs = kNeverAsked;
    return true;
}

/* The page is not on screen (the HMI plugin writes /fs/ram3/nbt-aa-hidden, nbt_decoder hides its window): the frames
 * are not written, so nothing is decoded. Back on screen a key frame is asked for. Same rule as cp_screen.c. */
static void pollHidden(Video& v, long long nowMs)
{
    if (nowMs - v.hiddenCheck < 200)
        return;
    v.hiddenCheck = nowMs;
    if (access("/fs/ram3/nbt-aa-hidden", F_OK) == 0) {
        if (!v.hiddenSince)
            v.hiddenSince = nowMs;
        if (!v.hidden && nowMs - v.hiddenSince >= 500) {
            v.hidden = true;
            printf("CL_VIDEO_PAGE_HIDDEN frames not written\n");
        }
    } else {
        v.hiddenSince = 0;
        if (v.hidden) {
            v.hidden = false;
            v.waitKey = true;
            v.lastKeyAskMs = kNeverAsked;
            printf("CL_VIDEO_PAGE_SHOWN key frame asked for\n");
        }
    }
}

/* SPS and PPS are remembered wherever they arrive, so they can be written in front of a later key frame. */
static void rememberParams(Video& v, const Nal& nal)
{
    const unsigned type = nalType(nal);
    if (type != NAL_SPS && type != NAL_PPS)
        return;
    uint8_t* to = type == NAL_SPS ? v.sps : v.pps;
    size_t& len = type == NAL_SPS ? v.spsLen : v.ppsLen;
    const size_t cap = type == NAL_SPS ? sizeof(v.sps) : sizeof(v.pps);
    if (nal.n > cap)
        return;
    if (len == nal.n && !memcmp(to, nal.p, nal.n))
        return; /* unchanged */
    memcpy(to, nal.p, nal.n);
    len = nal.n;
}

bool videoFeed(Video& v, const uint8_t* data, size_t size, long long nowMs)
{
    ++v.messages;
    pollHidden(v, nowMs);

    Nal nals[CL_MAX_NALS];
    bool prefixed = false;
    const unsigned count = videoFindNals(data, size, nals, CL_MAX_NALS, &prefixed);
    if (!count) {
        ++v.badNals;
        if (v.badNals <= 3)
            printf("CL_VIDEO_BODY_UNREADABLE bytes=%zu\n", size);
        return false;
    }
    v.nals += count;

    AccessUnit units[CL_MAX_UNITS];
    unsigned droppedUnits = 0, unknownFirstMb = 0;
    const unsigned n = videoAccessUnits(nals, count, units, CL_MAX_UNITS, &droppedUnits, &unknownFirstMb);
    v.dropped += droppedUnits;
    if (unknownFirstMb && !v.warnedUnknownFirstMb) {
        v.warnedUnknownFirstMb = true;
        printf("CL_VIDEO_FIRST_MB_UNREADABLE %u slices kept in their picture\n", unknownFirstMb);
    }

    bool wrote = false;
    for (unsigned i = 0; i < n; ++i) {
        const AccessUnit& u = units[i];
        const Nal* first = nals + u.first;
        ++v.units;

        /* A picture that starts in the middle of a frame: one slice, and not at macroblock 0. */
        if (u.count == 1 && isVcl(nalType(first[0])) && videoFirstMbInSlice(first[0].p, first[0].n) > 0) {
            ++v.continuations;
            if (!v.warnedContinuation) {
                v.warnedContinuation = true;
                printf("CL_VIDEO_CONTINUATION_DROPPED one message is not one picture on this phone\n");
            }
            continue;
        }

        for (unsigned k = 0; k < u.count; ++k)
            rememberParams(v, first[k]);

        if (v.hidden || (v.waitKey && !u.key) || !ensureFifo(v, nowMs)) {
            ++v.dropped;
            continue;
        }

        if (u.key) {
            if (v.spsLen && v.ppsLen) {
                writeOut(v, kStartCode, sizeof(kStartCode));
                writeOut(v, v.sps, v.spsLen);
                writeOut(v, kStartCode, sizeof(kStartCode));
                writeOut(v, v.pps, v.ppsLen);
                v.bytes += 8 + v.spsLen + v.ppsLen;
            } else if (!v.warnedNoParams) {
                v.warnedNoParams = true;
                printf("CL_VIDEO_KEY_WITHOUT_PARAMETERS no SPS/PPS seen yet\n");
            }
        }
        for (unsigned k = 0; k < u.count; ++k) {
            writeOut(v, kStartCode, sizeof(kStartCode));
            writeOut(v, first[k].p, first[k].n);
            v.bytes += sizeof(kStartCode) + first[k].n;
        }
        writeOut(v, kAud, sizeof(kAud));
        v.bytes += sizeof(kAud);

        ++v.frames;
        if (u.key) {
            ++v.keyFrames;
            v.waitKey = false;
        }
        v.lastFrameMs = nowMs;
        if (!v.firstFrameMs) {
            v.firstFrameMs = nowMs;
            printf("CL_VIDEO_FIRST_FRAME nals=%u key=%d prefixed=%d\n", u.count, (int)u.key, (int)prefixed);
        }
        wrote = true;
    }
    return wrote;
}

bool videoPollKeyFrame(Video& v, long long nowMs)
{
    if (v.hidden)
        return false;
    if (v.waitKey) /* still waiting for the first key frame of a stream: ask every second */
        return nowMs - v.lastKeyAskMs >= 1000;
    /* a still screen: nbt_decoder hides its window after 5 s without a picture (decoder.stale) */
    return nowMs - v.lastFrameMs >= 3000 && nowMs - v.lastKeyAskMs >= 3000;
}

void videoKeyFrameAsked(Video& v, long long nowMs)
{
    v.lastKeyAskMs = nowMs;
}

} // namespace cl
