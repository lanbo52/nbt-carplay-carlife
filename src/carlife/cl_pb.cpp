/* cl_pb.cpp: the hand-written protobuf encoder / decoder declared in cl_pb.h. */
#include "cl_pb.h"

#include <string.h>

namespace cl {

void Writer::raw(const void* p, size_t n)
{
    if (!ok)
        return;
    if (n > cap - len) {
        ok = false;
        return;
    }
    memcpy(buf + len, p, n);
    len += n;
}

void Writer::varint(uint64_t v)
{
    uint8_t tmp[10];
    size_t n = 0;
    do {
        tmp[n++] = (uint8_t)(v | 0x80);
        v >>= 7;
    } while (v);
    tmp[n - 1] &= 0x7F;
    raw(tmp, n);
}

void Writer::tag(int field, int wire)
{
    varint(((uint64_t)field << 3) | (uint64_t)(wire & 7));
}

void Writer::uint32(int field, uint32_t v)
{
    tag(field, PB_VARINT);
    varint(v);
}

void Writer::int32(int field, int32_t v)
{
    tag(field, PB_VARINT);
    varint((uint64_t)(int64_t)v); /* sign extended to 64 bit: 10 bytes for a negative value, as protobuf does */
}

void Writer::boolean(int field, bool v)
{
    tag(field, PB_VARINT);
    varint(v ? 1u : 0u);
}

void Writer::string(int field, const char* s)
{
    bytes(field, s, s ? strlen(s) : 0);
}

void Writer::bytes(int field, const void* p, size_t n)
{
    tag(field, PB_BYTES);
    varint(n);
    raw(p, n);
}

void Writer::sub(int field, const Writer& inner)
{
    if (!inner.ok) { /* the nested message did not fit: this one is broken too, do not write a short length */
        ok = false;
        return;
    }
    tag(field, PB_BYTES);
    varint(inner.len);
    raw(inner.buf, inner.len);
}

/* ---- reading ------------------------------------------------------------------------------------------------------- */

static bool readVarint(const uint8_t* buf, size_t len, size_t& pos, uint64_t& out)
{
    uint64_t v = 0;
    unsigned shift = 0;
    size_t p = pos;
    while (p < len) {
        const uint8_t b = buf[p++];
        if (shift > 63)
            return false; /* more than 10 bytes: malformed */
        v |= (uint64_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) {
            pos = p;
            out = v;
            return true;
        }
        shift += 7;
    }
    return false; /* truncated */
}

bool next(const uint8_t* buf, size_t len, size_t& pos, Field& f)
{
    uint64_t key = 0;
    if (!readVarint(buf, len, pos, key))
        return false;
    f.number = (int)(key >> 3);
    f.wire = (int)(key & 7);
    f.num = 0;
    f.data = 0;
    f.size = 0;
    if (f.number == 0)
        return false;

    switch (f.wire) {
    case PB_VARINT:
        if (!readVarint(buf, len, pos, f.num))
            return false;
        return true;
    case PB_FIXED64:
        if (len - pos < 8)
            return false;
        memcpy(&f.num, buf + pos, 8);
        pos += 8;
        return true;
    case PB_FIXED32: {
        uint32_t v = 0;
        if (len - pos < 4)
            return false;
        memcpy(&v, buf + pos, 4);
        pos += 4;
        f.num = v;
        return true;
    }
    case PB_BYTES: {
        uint64_t n = 0;
        if (!readVarint(buf, len, pos, n))
            return false;
        if (n > len - pos)
            return false;
        f.data = buf + pos;
        f.size = (size_t)n;
        pos += (size_t)n;
        return true;
    }
    default:
        return false; /* groups (3, 4) do not occur in CarLife */
    }
}

} // namespace cl
