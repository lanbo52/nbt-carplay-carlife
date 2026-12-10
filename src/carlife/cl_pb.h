/* cl_pb.h: the few protobuf operations CarLife needs, written by hand.
 *
 * CarLife's messages are protobuf 2.x. Only varint and length-delimited fields occur in the messages this project
 * sends or reads, so a full runtime (and the 2.5 source tree that comes with Baidu's library) is not needed.
 *
 * The tag is (field << 3) | wire type and is itself a varint: a field number of 16 or more needs two bytes. Writing
 * the tag as one byte works for every message with small field numbers and then corrupts the rest of the message
 * from the first large field on, which is why tag() below goes through the varint encoder.
 */
#ifndef CL_PB_H
#define CL_PB_H

#include <stddef.h>
#include <stdint.h>

namespace cl {

enum { PB_VARINT = 0, PB_FIXED64 = 1, PB_BYTES = 2, PB_FIXED32 = 5 };

/* ---- writing ------------------------------------------------------------------------------------------------------- */
struct Writer {
    uint8_t* buf;
    size_t cap;
    size_t len;
    bool ok; /* false once something did not fit; every later call is a no-op */

    void init(uint8_t* b, size_t c) { buf = b; cap = c; len = 0; ok = true; }

    void raw(const void* p, size_t n);
    void varint(uint64_t v);
    void tag(int field, int wire);
    void uint32(int field, uint32_t v);
    void int32(int field, int32_t v);   /* negative values take 10 bytes, as protobuf does */
    void boolean(int field, bool v);
    void string(int field, const char* s);            /* NUL terminated, without the NUL */
    void bytes(int field, const void* p, size_t n);
    void sub(int field, const Writer& inner);         /* a nested message, length-delimited */
};

/* ---- reading ------------------------------------------------------------------------------------------------------- */
struct Field {
    int number;              /* field number */
    int wire;                /* PB_* */
    uint64_t num;            /* PB_VARINT / PB_FIXED32 / PB_FIXED64: the value */
    const uint8_t* data;     /* PB_BYTES: the bytes */
    size_t size;
};

/* Reads the next field at pos, advances pos. False at the end of the buffer or on a malformed field (pos is then
 * left at the end, so a caller that stops on false cannot loop). */
bool next(const uint8_t* buf, size_t len, size_t& pos, Field& f);

inline uint32_t u32(const Field& f) { return (uint32_t)f.num; }
inline bool flag(const Field& f) { return f.num != 0; }

} // namespace cl

#endif /* CL_PB_H */
