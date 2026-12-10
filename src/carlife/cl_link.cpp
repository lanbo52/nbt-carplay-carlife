/* cl_link.cpp: CarLife's framing over the one bulk pair (see cl_link.h). */
#include "cl_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cl_proto.h"

namespace cl {

static inline uint32_t be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline uint16_t be16(const uint8_t* p)
{
    return (uint16_t)(((unsigned)p[0] << 8) | p[1]);
}

static inline void putBe32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static inline void putBe16(uint8_t* p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

/* CMD and CTRL carry the short 8 byte header, everything else the 12 byte one. */
static inline size_t innerHeadSize(uint32_t channel)
{
    return (channel == CL_CH_CMD || channel == CL_CH_CTRL) ? CL_HEAD_CMD : CL_HEAD_DATA;
}

bool linkInit(Link& l, Usb& usb, unsigned readTimeoutMs)
{
    memset(&l, 0, sizeof(l));
    l.usb = &usb;
    l.readTimeoutMs = readTimeoutMs;
    /* Two maximum frames plus slack: one being assembled and one already cut out of it. */
    l.rxCap = 2u * CL_MAX_FRAME + CL_OUTER_HEAD + CL_READ_CHUNK;
    l.rx = (uint8_t*)malloc(l.rxCap);
    if (!l.rx)
        return false;
    pthread_mutex_init(&l.tx, NULL);
    return true;
}

void linkFree(Link& l)
{
    if (l.rx) {
        free(l.rx);
        l.rx = NULL;
    }
    pthread_mutex_destroy(&l.tx);
}

/* A bulk OUT can be short; the rest has to follow, and the outer header and the inner message stay two transfers. */
static bool writeAll(Link& l, const uint8_t* p, size_t n)
{
    while (n) {
        const unsigned chunk = n > 65536u ? 65536u : (unsigned)n;
        unsigned actual = 0;
        if (!usbWrite(*l.usb, p, chunk, 2000, actual) || actual == 0)
            return false;
        if (actual < chunk)
            ++l.shortReads;
        p += actual;
        n -= actual;
    }
    return true;
}

bool linkSend(Link& l, uint32_t channel, uint32_t type, const void* body, size_t size, uint32_t timestamp)
{
    const size_t head = innerHeadSize(channel);
    if (size > CL_MAX_FRAME)
        return false;
    if (head == CL_HEAD_CMD && size > 0xFFFFu)
        return false; /* the short header cannot carry it */

    uint8_t* inner = (uint8_t*)malloc(head + size);
    if (!inner)
        return false;
    if (head == CL_HEAD_CMD) {
        putBe16(inner, (uint16_t)size);
        putBe16(inner + 2, 0); /* reserved */
        putBe32(inner + 4, type);
    } else {
        putBe32(inner, (uint32_t)size);
        putBe32(inner + 4, timestamp);
        putBe32(inner + 8, type);
    }
    if (size)
        memcpy(inner + head, body, size);

    uint8_t outer[CL_OUTER_HEAD];
    putBe32(outer, channel);
    putBe32(outer + 4, (uint32_t)(head + size));

    pthread_mutex_lock(&l.tx);
    const bool ok = writeAll(l, outer, sizeof(outer)) && writeAll(l, inner, head + size);
    pthread_mutex_unlock(&l.tx);
    free(inner);
    if (ok)
        ++l.frames;
    return ok;
}

/* Moves the unread tail to the front so there is room for another read. */
static void compact(Link& l)
{
    if (!l.rxPos)
        return;
    memmove(l.rx, l.rx + l.rxPos, l.rxLen - l.rxPos);
    l.rxLen -= l.rxPos;
    l.rxPos = 0;
}

static bool fill(Link& l)
{
    unsigned actual = 0;
    bool timedOut = false;
    if (l.rxLen == l.rxCap) {
        if (l.rxPos) {
            compact(l);
        } else {
            /* A single frame larger than the buffer: refuse it rather than grow without a bound. */
            printf("CL_LINK_FRAME_TOO_LARGE buffered=%zu cap=%zu\n", l.rxLen, l.rxCap);
            l.rxLen = l.rxPos = 0;
            ++l.refused;
            l.status = LINK_BROKEN;
            return false;
        }
    }
    const unsigned want = l.rxCap - l.rxLen > CL_READ_CHUNK ? CL_READ_CHUNK : (unsigned)(l.rxCap - l.rxLen);
    if (!usbRead(*l.usb, l.rx + l.rxLen, want, l.readTimeoutMs, actual, &timedOut)) {
        l.status = timedOut ? LINK_TIMEOUT : LINK_BROKEN;
        return false;
    }
    if (!actual) {
        /* A short read with no data is not an error on its own; the caller's timeout decides. */
        l.status = LINK_TIMEOUT;
        return false;
    }
    l.rxLen += actual;
    l.bytes += actual;
    return true;
}

bool linkRecv(Link& l, Message& m)
{
    l.status = LINK_OK;
    for (;;) {
        const size_t have = l.rxLen - l.rxPos;
        if (have >= CL_OUTER_HEAD) {
            const uint8_t* p = l.rx + l.rxPos;
            const uint32_t channel = be32(p);
            const uint32_t innerLen = be32(p + 4);
            if (channel < CL_CH_CMD || channel > CL_CH_CTRL || innerLen < innerHeadSize(channel) ||
                innerLen > CL_MAX_FRAME) {
                /* Not a frame we can place. The stream cannot be resynchronised safely on a bulk pipe, so the
                 * session ends here instead of guessing where the next header is. */
                printf("CL_LINK_BAD_OUTER channel=%u inner=%u buffered=%zu\n", channel, innerLen, have);
                ++l.refused;
                l.status = LINK_BROKEN;
                return false;
            }
            if (have >= CL_OUTER_HEAD + innerLen) {
                const uint8_t* inner = p + CL_OUTER_HEAD;
                const size_t head = innerHeadSize(channel);
                const uint32_t bodyLen = head == CL_HEAD_CMD ? be16(inner) : be32(inner);
                if (bodyLen != innerLen - head) {
                    printf("CL_LINK_LENGTH_MISMATCH channel=%u inner=%u body=%u\n", channel, innerLen, bodyLen);
                    ++l.refused;
                    l.rxPos += CL_OUTER_HEAD + innerLen;
                    if (l.rxPos == l.rxLen)
                        l.rxLen = l.rxPos = 0;
                    continue; /* drop this one frame, the stream itself is still in step */
                }
                m.channel = channel;
                m.type = be32(inner + (head == CL_HEAD_CMD ? 4 : 8));
                m.timestamp = head == CL_HEAD_CMD ? 0 : be32(inner + 4);
                m.body = inner + head;
                m.size = bodyLen;
                l.rxPos += CL_OUTER_HEAD + innerLen;
                if (l.rxPos == l.rxLen)
                    l.rxLen = l.rxPos = 0;
                return true;
            }
        }
        if (have == l.rxCap)
            compact(l);
        if (!fill(l))
            return false;
    }
}

} // namespace cl
