// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)
#ifndef CAR_PTT_HPP
#define CAR_PTT_HPP

// Steering-wheel voice (PTT) button: MOST FBlock 0x15 (MFL) inst 02, fkt 0x512 (PTTButton1), Status, 1 byte
// (1 pressed, 0 released, 3 cancel, 2 ignored). Copies only: the HMI still gets it (short press = BMW voice dialog, long
// press = phone voice session). The HMI times a long press itself (750 ms, HmiMain3D onPTTButtonStatus @0x252334); so
// does this class, from the time each message was received. tick() fires the long press while the button is still held;
// feed() only reports it on the release. Pure: host-tested in tests/test_ptt.cpp.

#include <stdint.h>

namespace nbt {
namespace car {

class PttTracker {
public:
    enum { kLongPressMs = 750 };
    enum Kind { kPressed, kIgnored, kCancelled, kReleasedShort, kReleasedLong };
    struct Result {
        Kind kind;
        uint32_t heldMs;    // for the two released kinds
    };

    PttTracker() : held_(false), downMs_(0), longFired_(false) {}

    Result feed(uint8_t state, uint32_t rxMs) {
        Result r;
        r.heldMs = 0;
        if (state == 1) {
            if (!held_) {   // a duplicate press must not restart the 750 ms window
                held_ = true;
                downMs_ = rxMs;
                longFired_ = false;
            }
            r.kind = kPressed;
            return r;
        }
        if (state != 0 && state != 3) {
            r.kind = kIgnored;
            return r;
        }
        bool wasDown = held_;
        r.heldMs = wasDown ? rxMs - downMs_ : 0;
        held_ = false;
        if (state == 3) r.kind = kCancelled;
        else r.kind = (wasDown && r.heldMs >= (uint32_t)kLongPressMs) ? kReleasedLong : kReleasedShort;
        return r;
    }

    // The long press fires while the button is still held: true exactly once, at 750 ms. The caller sends the phone's
    // voice key then; feed() still reports kReleasedLong on the release, but longFired() tells it not to send again.
    bool tick(uint32_t nowMs) {
        if (!held_ || longFired_) return false;
        if ((uint32_t)(nowMs - downMs_) < (uint32_t)kLongPressMs) return false;
        longFired_ = true;
        return true;
    }

    bool longFired() const { return longFired_; }

    void reset() { held_ = false; longFired_ = false; }
    bool held() const { return held_; }

private:
    bool held_;
    uint32_t downMs_;
    bool longFired_;
};

} // namespace car
} // namespace nbt

#endif
