// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)
#include "car/ccs_input.hpp"

#include <pthread.h>
#include <stdio.h>
#include <time.h>

namespace nbt {
namespace car {

namespace {

const uint8_t kFBlockController = 0xE5;
const uint8_t kFBlockSteeringWheel = 0x15;
const int kFktPttButton1 = 0x512;

// The PTT tracker is fed on the DSI callback thread and polled from the main loop. One controller per process.
pthread_mutex_t g_pttMx = PTHREAD_MUTEX_INITIALIZER;

uint32_t pttNowMs() {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000);
}

// Registered as device controllers, as test_controls does. Delivery itself is switched on by the client's subscriptions
// (GPS arrived with no key), but E5 and 15 without their keys is untested on the car.
const uint16_t kDevCtrlKeys[] = { 0xE510, 0xE503, 0xE505, 0xE512, 0xE514, 0xE501, 0xE502, 0x1502 };

} // namespace

CcsInput::CcsInput() : pttAssistant_(false), cb_(NULL), user_(NULL), statusLogged_(0), ccsLogged_(0) {}

bool CcsInput::attach(most::Client& client, const CcsConfig& cfg, CcsEventCb cb, void* user) {
    cb_ = cb;
    user_ = user;
    applyCcsConfig(cfg, dec_);
    pttAssistant_ = cfg.pttAssistant;
    printf("[Knob] iDrive controller input: instance %02X (CCS35up C46/C47) or %02X (CCS C10/C20), rotary%s, keys:",
           cfg.inst, cfg.ccsInst, cfg.invert ? " inverted" : "");
    for (int s = 0; s < CCS_SLOTS; ++s) printf(" %s=%u", CcsDecoder::slotName(s), dec_.slotKey(s));
    printf("\n");

    bool ok = client.addRoute(kFBlockController, most::kAny, most::kAny, most::kAny, &CcsInput::controllerTramp, this) &&
              client.addRoute(kFBlockSteeringWheel, most::kAny, kFktPttButton1, most::kOpStatus, &CcsInput::pttTramp, this) &&
              client.addLinkListener(&CcsInput::linkTramp, this);
    for (size_t i = 0; ok && i < sizeof(kDevCtrlKeys) / sizeof(kDevCtrlKeys[0]); ++i) ok = client.addDevCtrl(kDevCtrlKeys[i]);
    if (!ok) printf("[Knob] no room on the MOST client: knob/keys disabled\n");
    return ok;
}

void CcsInput::controllerTramp(const most::View& m, void* self) { static_cast<CcsInput*>(self)->onController(m); }
void CcsInput::pttTramp(const most::View& m, void* self) { static_cast<CcsInput*>(self)->onPtt(m); }
void CcsInput::linkTramp(most::LinkState s, void* self) { static_cast<CcsInput*>(self)->onLink(s); }

void CcsInput::onLink(most::LinkState s) {
    if (s == most::kUp) return;
    pthread_mutex_lock(&g_pttMx);
    ptt_.reset();
    pthread_mutex_unlock(&g_pttMx);
    CcsEvent ev[CCS_MAX_RESET_EVENTS];
    int n = dec_.reset(ev, CCS_MAX_RESET_EVENTS);
    for (int i = 0; i < n; ++i) {
        printf("[Knob] %s released: MOST link %s\n", ev[i].what, most::linkStateName(s));
        if (cb_ && ev[i].keycode) cb_(ev[i], user_);
    }
}

void CcsInput::sendAssistant(const char* why) {
    if (!cb_) return;
    CcsEvent ev;
    ev.kind = 1; ev.keycode = AAK_SEARCH; ev.delta = 0; ev.what = "PTT"; ev.cancel = 0;
    ev.down = 1; cb_(ev, user_);
    ev.down = 0; cb_(ev, user_);
    printf("[PTT] %s\n", why);
}

void CcsInput::pollLongPress() {
    if (!pttAssistant_ || !cb_) return;
    pthread_mutex_lock(&g_pttMx);
    const bool due = ptt_.tick(pttNowMs());
    pthread_mutex_unlock(&g_pttMx);
    if (due) sendAssistant("long press reached 750 ms: voice key sent while held");
}

// The steering-wheel voice button: see car/ptt.hpp. Observe-only unless NBT_PTT_ASSISTANT=1, which sends the Assistant
// key (AA keycode 84 SEARCH, advertised on input channel 7) as soon as the press reaches 750 ms. The release then only
// logs; the old release wait made Siri / CarLife start after the driver let go.
void CcsInput::onPtt(const most::View& m) {
    if (m.len == 0) return;
    unsigned v = m.data[0];
    pthread_mutex_lock(&g_pttMx);
    PttTracker::Result r = ptt_.feed((uint8_t)v, m.rxMs);
    const bool fired = ptt_.longFired();
    pthread_mutex_unlock(&g_pttMx);
    if (r.kind == PttTracker::kPressed) {
        printf("[PTT] voice button pressed (15/%02X fkt 512 = 01)\n", m.inst);
        return;
    }
    if (r.kind == PttTracker::kIgnored) { printf("[PTT] voice button state %u (ignored)\n", v); return; }
    if (r.kind == PttTracker::kCancelled) { printf("[PTT] voice button cancelled\n"); return; }
    bool lng = r.kind == PttTracker::kReleasedLong;
    const char* how = lng ? (fired ? ": voice key already sent while held"
                                    : pttAssistant_ ? ": voice key on release (timer missed)"
                                                    : "; NBT_PTT_ASSISTANT=1 would start the Assistant")
                          : ": iDrive voice";
    printf("[PTT] voice button released after %u ms (%s press%s)\n", (unsigned)r.heldMs, lng ? "long" : "short", how);
    if (lng && pttAssistant_ && cb_ && !fired) sendAssistant("long press: voice key sent on release (timer missed)");
}

void CcsInput::onController(const most::View& m) {
    if (m.fkt == 0xC10 || m.fkt == 0xC20) {
        // Older CCS controller protocol: layout from the firmware, not yet confirmed on a car -> log raw.
        if (ccsLogged_ < 40) {
            ++ccsLogged_;
            printf("[Knob] E5/%02X fkt=%03X op=%X len=%u (CCS protocol):", m.inst, m.fkt, m.op, (unsigned)m.len);
            for (size_t i = 0; i < m.len && i < 16; ++i) printf(" %02x", m.data[i]);
            printf("\n");
        }
    }
    if (m.fkt == 0xC46 || m.fkt == 0xC47 || m.fkt == 0xC4F) {
        ++statusLogged_;
        if (statusLogged_ <= 3 || (m.fkt == 0xC46 && m.len >= 7 && (m.data[3] || m.data[5] || m.data[6]))) {
            printf("[Knob] E5/%02X fkt=%03X op=%X len=%u:", m.inst, m.fkt, m.op, (unsigned)m.len);
            for (size_t i = 0; i < m.len && i < 16; ++i) printf(" %02x", m.data[i]);
            printf("\n");
        }
    }
    CcsEvent ev[16];
    int n = dec_.feed(m.fblock, m.inst, m.fkt, m.op, m.len ? m.data : NULL, m.len, ev, 16);
    for (int i = 0; i < n; ++i) {
        if (ev[i].kind == 2)
            printf("[Knob] %s delta=%d -> AA relative key %u\n", ev[i].what, ev[i].delta, ev[i].keycode);
        else
            printf("[Knob] %s %s -> AA key %u%s\n", ev[i].what, ev[i].down ? "down" : "up", ev[i].keycode,
                   ev[i].keycode ? "" : " (unmapped, not sent)");
        // NBT-Project 2026-11-17: hard keys with keycode 0 go to the callback too (nbt_knob: NAV opens Android Auto,
        // iDrive keys hide the picture); before, the callback never saw them (car log: "NAV down -> AA key 0").
        if (cb_ && (ev[i].kind == 2 || ev[i].kind == 1 || ev[i].keycode)) cb_(ev[i], user_);
    }
}

} // namespace car
} // namespace nbt
