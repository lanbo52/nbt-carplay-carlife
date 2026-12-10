/* cl_session.cpp: one CarLife session (see cl_session.h). */
#include "cl_session.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../android_auto/aa_media_out.hpp"
#include "cl_link.h"
#include "cl_msg.h"
#include "cl_pb.h"
#include "cl_proto.h"
#include "cl_usb.h"
#include "cl_video.h"

namespace cl {
namespace {

long long nowMs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* The head unit's Android Auto sound goes into io-amp input_stereo_1 (main source f6); CarLife's media and
 * navigation voice use the same two Android Auto channels, so aa_media_out needs no change at all. */
const uint8_t kAaMedia = 9;    /* CarLife's MEDIA channel (3) */
const uint8_t kAaGuidance = 8; /* CarLife's TTS channel (4) */

const char* const kMediaStateFile = "/fs/ram3/nbt-aa-media";
const char* const kNowPlayingFile = "/fs/ram3/nbt-aa-nowplaying";
const char* const kShowFile = "/fs/ram3/nbt-aa-show";
/* nbt_carlife runs with the runtime directory as its working directory (native_service chdir()s there); native_service
 * reads this file after the child ends to tell a phone-side end (do not reset USB) from a link failure. */
const char* const kExitFile = "carlife.exit";

/* CarLife navigation -> the same nav.state that Android Auto / CarPlay use for nbt_cluster.
 *
 * The protobuf's nextTurn is NOT Android Auto's maneuver type. The mapping below follows the 74-entry table recovered
 * from the CarLife reference app's b8/a.smali (raw -> Amap ICON), then maps that ICON to the Android Auto TYPE_* values
 * that nbt_cluster.cpp draws. Reference:
 * https://github.com/jjuugk/CarPToCarL/blob/main/app/src/main/java/io/github/shaonialife/carptocar/carlife/CarLifeNaviGuide.kt
 *
 * Unknown codes deliberately return 0 and hide the guidance. nbt_cluster draws type 0 as straight ahead, so writing an
 * unknown code there would invent a direction; a missing arrow is safer than a wrong one. */
enum CarlifeIcon {
    CL_ICON_NONE = 0, CL_ICON_CAR_SELF = 1, CL_ICON_LEFT = 2, CL_ICON_RIGHT = 3, CL_ICON_LEFT_FRONT = 4,
    CL_ICON_RIGHT_FRONT = 5, CL_ICON_LEFT_BACK = 6, CL_ICON_RIGHT_BACK = 7, CL_ICON_UTURN = 8,
    CL_ICON_STRAIGHT = 9, CL_ICON_WAYPOINT = 10, CL_ICON_ROUNDABOUT_ENTER = 11, CL_ICON_ROUNDABOUT_EXIT = 12,
    CL_ICON_SERVICE = 13, CL_ICON_TOLL = 14, CL_ICON_DEST = 15, CL_ICON_TUNNEL = 16
};

int carlifeRawToIcon(long raw)
{
    switch (raw) {
    case 1: case 13: case 14: case 15: case 16: case 17: case 22: case 32: case 33: case 34: case 35: case 36:
    case 37: case 38: case 40: case 42: case 43: case 44: case 45: case 46: case 47: case 48: case 49:
        return CL_ICON_STRAIGHT;
    case 2: case 12: case 19: case 21: case 41: case 55: case 57: case 58: case 62:
        return CL_ICON_RIGHT_FRONT;
    case 3: case 56: case 63:
        return CL_ICON_RIGHT;
    case 4: case 59:
        return CL_ICON_RIGHT_BACK;
    case 5: case 64: case 65: case 66: case 67: case 68:
        return CL_ICON_UTURN;
    case 6: case 52:
        return CL_ICON_LEFT_BACK;
    case 7: case 50: case 60:
        return CL_ICON_LEFT;
    case 8: case 11: case 18: case 20: case 39: case 51: case 53: case 54: case 61:
        return CL_ICON_LEFT_FRONT;
    case 9: case 69: case 70: case 71: case 72: case 73: case 74: case 75: case 76:
        return CL_ICON_ROUNDABOUT_ENTER;
    case 10:
        return CL_ICON_ROUNDABOUT_EXIT;
    case 23:
        return CL_ICON_CAR_SELF;
    case 24:
        return CL_ICON_DEST;
    case 25: case 26: case 27: case 28:
        return CL_ICON_WAYPOINT;
    case 31:
        return CL_ICON_TOLL;
    default:
        return CL_ICON_NONE;
    }
}

int carlifeIconToAaType(int icon)
{
    switch (icon) {
    case CL_ICON_LEFT: return 7;                 // TURN_LEFT
    case CL_ICON_RIGHT: return 8;                // TURN_RIGHT
    case CL_ICON_LEFT_FRONT: return 5;           // SLIGHT_LEFT
    case CL_ICON_RIGHT_FRONT: return 6;          // SLIGHT_RIGHT
    case CL_ICON_LEFT_BACK: return 9;            // SHARP_LEFT
    case CL_ICON_RIGHT_BACK: return 10;          // SHARP_RIGHT
    case CL_ICON_UTURN: return 11;               // U_TURN_LEFT
    case CL_ICON_STRAIGHT: return 2;             // NAME_CHANGE / continue straight
    case CL_ICON_ROUNDABOUT_ENTER:
    case CL_ICON_ROUNDABOUT_EXIT: return 29;     // generic roundabout; CarLife supplies no exit angle here
    case CL_ICON_WAYPOINT:
    case CL_ICON_SERVICE:
    case CL_ICON_TOLL:
    case CL_ICON_DEST: return 39;                // destination flag
    default: return 0;                           // CAR_SELF / ENTER_TUNNEL / unknown: no invented arrow
    }
}

void writeCarlifeNav(long action, long rawTurn, const char* road, long remain)
{
    static unsigned seq = 0;
    const int type = carlifeIconToAaType(carlifeRawToIcon(rawTurn));
    const int status = action != 3 && type != 0 ? 1 : 0;  // 3 = guidance ended; unknown = hide, not straight ahead
    char distText[24] = "";
    int unit = 0;
    if (status && remain >= 0) {
        if (remain >= 1000) {
            unit = 2;
            snprintf(distText, sizeof(distText), "%.1f", remain / 1000.0);
            char* dot = strchr(distText, '.');
            if (dot && dot[1] == '0' && dot[2] == 0) *dot = 0;
        } else {
            unit = 1;
            snprintf(distText, sizeof(distText), "%ld", remain);
        }
    }
    char buf[768];
    const int n = snprintf(buf, sizeof(buf),
                           "seq=%u\nstatus=%d\ntype=%d\nangle=0\nhas_angle=0\ndist_m=%ld\ndist_text=%s\nunit=%d\n"
                           "road=%s\ntype2=-1\nroad2=\nlanes=\n",
                           ++seq, status, type, status && remain >= 0 ? remain : -1L, distText, unit,
                           road ? road : "");
    if (n <= 0 || n >= (int)sizeof(buf)) return;
    const char* const tmp = "/fs/ram3/nbt-aa-native/nav.state.carlife.tmp";
    const char* const dst = "/fs/ram3/nbt-aa-native/nav.state";
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    const ssize_t written = write(fd, buf, (size_t)n);
    close(fd);
    if (written == n) {
        rename(tmp, dst);
        printf("CL_NAVI_CLUSTER status=%d type=%d raw=%ld dist=%ld%s road=\"%s\"\n", status, type, rawTurn, remain,
               unit == 2 ? "km" : unit == 1 ? "m" : "", road ? road : "");
    }
}

/* The handshake. Every step is sent without waiting; the phone's answer moves on at once, and a deadline moves on
 * anyway. */
enum { STEP_VERSION, STEP_HU_INFO, STEP_AUTHEN, STEP_AUTHEN_RESULT, STEP_VIDEO_INIT, STEP_START, STEP_RUNNING };

/* How long the phone gets to ask for the feature config (0x00010051) before the head unit sends it unasked.
 * 3 s: long enough that a phone which asks is served once, as its answer, and short enough that a phone which
 * never asks still gets it before it settles on its own audio default. */
const long long kFeatureConfigWaitMs = 3000;

/* How long the phone may say nothing at all before the session is called dead, while the page is on screen.
 *
 * 1.5 used 15 s, on the assumption that the phone sends a video heartbeat every second. The OPPO PKT110 of this car
 * never sends one - heartbeats=0 in every CL_STATS of 2026-12-06, 12-07 and 12-08 - and a phone on a still screen
 * throttles its encoder down to nothing (car 2026-12-08: 145 VIDEO_DATA messages per 10 s, then 44 in 11 s, then
 * silence, and a session that had run 182 s ended in CL_SESSION_PHONE_SILENT right after a normal CL_STATS line).
 * Silence alone is therefore a weak sign of death: an unplugged phone gives CL_SESSION_LINK_BROKEN instead, and a
 * still screen gives silence. 90 s is long enough not to kill a standstill, short enough to give up on a hung phone. */
const long long kPhoneSilentMs = 90000;

/* How long the phone may say nothing before the session stops trusting the silence and asks for a key frame.
 *
 * 0x0001800B is one small CMD message; a phone that is alive answers it with a key frame. This is the probe that
 * makes kPhoneSilentMs safe: a phone that went quiet on a still screen is woken up long before the session would be
 * ended, and only a phone that answers neither the probe nor anything else is given up on. */
const long long kSilenceProbeMs = 20000;

/* How many probes may go unanswered in a row before the phone is treated as gone.
 *
 * kPhoneSilentMs alone is not enough: every message resets the silence, so a phone that answers a probe once and then
 * dies keeps starting over (host simulation: probes at 45 s, 65 s, 85 s, 105 s and the session only ended at 115 s).
 * Four probes span the 20 s to 90 s window, so a phone that answers even one of them in that window lives on; one that
 * answers none has been given four chances and is gone. */
const unsigned kUnansweredProbesMax = 4;

/* How long after CL_HANDSHAKE_DONE the phone may send no picture before the session is called failed.
 * 1.6 used 30 s; a cold CarLife start on a slow phone (permission dialog, app still coming up) can take longer, and
 * ending the session only makes the phone start over. 60 s gives it room; the phone's own SCREEN_OFF/BACKGROUND state
 * pauses this timer entirely (setPhoneBackground). */
const long long kNoPictureMs = 60000;


struct Session {
    Options opt;
    Usb usb;
    Link link;
    Video video;
    volatile sig_atomic_t stop;
    bool linkReady, videoReady, audioReady;

    int step;
    long long stepAt;
    unsigned stepWaitMs;
    bool gotAuthenResponse;
    unsigned mdWidth, mdHeight, mdFrameRate;

    int mediaState;      /* what is in kMediaStateFile: 0 nothing, 2 playing, 3 paused */
    bool mediaPlayable, ttsPlayable;
    char lastSong[192], lastArtist[192];

    pthread_t inputThread;
    bool inputOn;

    unsigned long long cmd, videoData, heartbeats, mediaData, ttsData, vr, ctrl, unknown, keysSent, keyAsks;
    unsigned unknownLogged;
    long long lastMessageMs, lastPictureMs, beganMs, startedMs, nextLogMs;
    /* When the last "are you alive" key-frame request went out, how many have gone out (see kSilenceProbeMs), and how
     * many in a row went unanswered (see kUnansweredProbesMax). */
    long long lastProbeMs;
    unsigned long long probes;
    unsigned unansweredProbes;
    int silentWarnings;
    /* The phone says its screen is off (SCREEN_OFF) or the CarLife app is in the background (BACKGROUND). While that
     * is true the silence and no-picture timers are paused: a backgrounded app is not a dead phone. */
    bool phoneBackground;
    /* Why the session ended; written to kExitFile for native_service. */
    const char* exitReason;
    long long exitQuietMs;
    unsigned long long exitProbes;
    /* The feature config is sent once. It waits for the phone to ask; a phone that never asks (the OPPO PKT110 of
     * this car) is served when featureConfigAtMs passes. featureConfigSent: it went out, in one way or the other. */
    long long featureConfigAtMs;
    bool featureConfigSent;
};

Session g;

/* The phone's own state (CL_MSG_SCREEN_ON/OFF, FOREGROUND/BACKGROUND, USERPRESENT). A backgrounded CarLife app is not
 * a dead phone: while it says background, the silence probe and the no-picture deadline are paused. Coming back to the
 * foreground restarts both clocks from now, so an app that was away for minutes gets a full window to resume. */
void setPhoneBackground(bool background, long long now, const char* what)
{
    if (g.phoneBackground == background)
        return;
    g.phoneBackground = background;
    if (background) {
        printf("CL_PHONE_STATE %s: silence/no-picture timers paused\n", what ? what : "background");
        return;
    }
    g.lastMessageMs = now;
    g.lastProbeMs = now;
    g.unansweredProbes = 0;
    if (!g.lastPictureMs)
        g.startedMs = now;
    printf("CL_PHONE_STATE %s: timers resumed\n", what ? what : "foreground");
}

const char* stepName(int s)
{
    switch (s) {
    case STEP_VERSION:
        return "hu_protocol_version";
    case STEP_HU_INFO:
        return "hu_info";
    case STEP_AUTHEN:
        return "hu_authen_request";
    case STEP_AUTHEN_RESULT:
        return "hu_authen_result";
    case STEP_VIDEO_INIT:
        return "video_encoder_init";
    case STEP_START:
        return "video_encoder_start";
    default:
        return "running";
    }
}

uint32_t expectedFor(int s)
{
    switch (s) {
    case STEP_VERSION:
        return CL_MSG_PROTOCOL_VERSION_MATCH;
    case STEP_HU_INFO:
        return CL_MSG_MD_INFO;
    case STEP_AUTHEN:
        return CL_MSG_MD_AUTHEN_RESPONSE;
    case STEP_AUTHEN_RESULT:
        return CL_MSG_MD_AUTHEN_RESULT;
    case STEP_VIDEO_INIT:
        return CL_MSG_VIDEO_ENCODER_INIT_DONE;
    default:
        return 0;
    }
}

/* ---- sending -------------------------------------------------------------------------------------------------------- */

bool sendCmd(uint32_t type, const void* body, size_t size)
{
    return linkSend(g.link, CL_CH_CMD, type, body, size);
}

/* The feature config this head unit offers the phone, in one CarlifeFeatureConfigList.
 *
 * CONNECT_TYPE (2 = USB): from the two 2026 reports of real phones, not from the 2018 library.
 *
 * AUDIO_TRANSMISSION_MODE (0 = CarLife's own audio channels, not Bluetooth): Baidu's vehicle SDK defines the key as
 * "0:carlife audio path ; 1:BT audio path" (CarLife-Android-Vehicle-V2.0 carlife-sdk Configs.java,
 * FEATURE_CONFIG_AUDIO_TRANSMISSION_MODE) and its sample bdcf ships AUDIO_TRANSMISSION_MODE=0 ("专用独立通道传输").
 * Without it a phone may keep its own default and put music on Bluetooth: a 381 s car session on 2026-12-07 showed
 * media=0 tts=0 in every CL_STATS while CL_MEDIA_PROGRESS advanced, CL_AUDIO_media_INIT never came and
 * /fs/ram3/nbt-aa-media was never written, so nbt_knob never switched the source. 0 is what makes the phone send
 * channels 3 (media) and 4 (TTS), which nbt::mediaout plays on input_stereo_1. */
void putFeatureConfig(const char* why)
{
    if (!g.opt.featureConfig) {
        printf("CL_FEATURE_CONFIG_%s (not sent, --no-feature-config)\n", why);
        return;
    }
    const FeatureConfig keys[] = {
        { "CONNECT_TYPE", 2 },            /* USB */
        { "AUDIO_TRANSMISSION_MODE", 0 }, /* CarLife's own audio channels, not Bluetooth */
    };
    uint8_t body[128];
    const size_t n = msgFeatureConfigList(body, sizeof(body), keys, sizeof(keys) / sizeof(keys[0]));
    if (n && sendCmd(CL_MSG_HU_FEATURE_CONFIG_RESPONSE, body, n)) {
        g.featureConfigSent = true;      /* once, whichever way it went out */
        printf("CL_FEATURE_CONFIG_SENT %s CONNECT_TYPE=2 AUDIO_TRANSMISSION_MODE=0\n", why);
    } else
        printf("CL_FEATURE_CONFIG_SEND_FAILED %s\n", why);
}

void sendStep(int s)
{
    uint8_t body[1024];
    size_t n = 0;
    uint32_t type = 0;
    switch (s) {
    case STEP_VERSION:
        n = msgProtocolVersion(body, sizeof(body), CL_PROTOCOL_MAJOR, CL_PROTOCOL_MINOR);
        type = CL_MSG_HU_PROTOCOL_VERSION;
        break;
    case STEP_HU_INFO:
        n = msgDeviceInfo(body, sizeof(body));
        type = CL_MSG_HU_INFO;
        break;
    case STEP_AUTHEN:
        /* the value Baidu's own test sends (CarLifeLibTest.cpp:130). With protocol 3.0 the phone does not encrypt
         * its answer, so nothing here depends on it. */
        n = msgAuthenRequest(body, sizeof(body), "CarLife_1.0.0");
        type = CL_MSG_HU_AUTHEN_REQUEST;
        break;
    case STEP_AUTHEN_RESULT:
        n = msgAuthenResult(body, sizeof(body), true);
        type = CL_MSG_HU_AUTHEN_RESULT;
        break;
    case STEP_VIDEO_INIT:
        n = msgVideoEncoderInit(body, sizeof(body), g.opt.width, g.opt.height, g.opt.frameRate);
        type = CL_MSG_VIDEO_ENCODER_INIT;
        break;
    case STEP_START:
        type = CL_MSG_VIDEO_ENCODER_START;
        break;
    default:
        return;
    }
    g.step = s;
    g.stepAt = nowMs();
    /* How long this step may wait for its answer before the handshake moves on anyway.
     *
     * STEP_VERSION / STEP_HU_INFO / STEP_AUTHEN: the phone answers these, and quickly (car 2026-12-06..08: MATCH and
     * the 168 byte phone info arrive at once), so the deadline is generous and costs nothing.
     * STEP_VIDEO_INIT: 2 s because Baidu's test waits 2 s between VIDEO_ENCODER_INIT and START (CarLifeLibTest.cpp:281)
     * and that wait is part of the protocol, not a timeout.
     * STEP_AUTHEN_RESULT: the phone of this car never sends 0x0001004B (five sessions on 2026-12-06, again in every
     * session since); it answers with screen_on / foreground / module_status instead, none of which asks for a
     * result. A phone that does send it does so within a frame or two, so 400 ms is enough for both.
     * STEP_START: nothing answers this at all - 0x00018009 has no reply in any report - so the wait was pure dead
     * time in front of every single session. 200 ms only keeps the order (START, then the picture). */
    g.stepWaitMs = s == STEP_VIDEO_INIT   ? 2000
                   : s == STEP_START      ? 200
                   : s == STEP_AUTHEN_RESULT ? 400
                                          : 1500;
    if (!n && s != STEP_START) {
        printf("CL_HANDSHAKE_BODY_TOO_LARGE %s\n", stepName(s));
        g.stop = 1;
        return;
    }
    if (!sendCmd(type, body, n)) {
        printf("CL_HANDSHAKE_SEND_FAILED %s\n", stepName(s));
        g.stop = 1;
        return;
    }
    printf("CL_HANDSHAKE_SEND %s (%zu bytes)\n", stepName(s), n);
    if (s == STEP_VIDEO_INIT)
        printf("CL_VIDEO_REQUESTED %ux%u@%u\n", g.opt.width, g.opt.height, g.opt.frameRate);
}

void nextStep()
{
    int s = g.step + 1;
    if (s == STEP_AUTHEN_RESULT && !g.gotAuthenResponse) {
        /* No answer to the request: claiming a result would be a lie the phone might act on. */
        printf("CL_HANDSHAKE_NO_AUTHEN_RESPONSE no result sent\n");
        s = STEP_VIDEO_INIT;
    }
    if (s >= STEP_RUNNING) {
        g.step = STEP_RUNNING;
        g.startedMs = nowMs();
        puts("CL_HANDSHAKE_DONE");
        /* The feature config is NOT sent here any more (2026-12-08, user: a Xiaomi phone showed its music page and
         * then fell back to its own desktop when it got the list twice - once here and once as the answer to its
         * 0x00010051). It is sent once: as the answer to the phone's request, or, for a phone that never asks (the
         * OPPO PKT110 of this car: 381 s without sound until it was pushed), when kFeatureConfigWaitMs has passed
         * without a request. Both paths send the same list; see putFeatureConfig for the two keys. */
        g.featureConfigAtMs = g.startedMs + kFeatureConfigWaitMs;
        g.featureConfigSent = false;
        return;
    }
    sendStep(s);
}

/* ---- the state nbt_knob and the HMI read -------------------------------------------------------------------------- */

/* .tmp -> check -> rename: a reader never sees half a file (docs/DEVELOPMENT.md). */
void writeFileAtomic(const char* path, const char* text)
{
    char tmp[256];
    const size_t n = strlen(text);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    const bool ok = write(fd, text, n) == (ssize_t)n;
    close(fd);
    if (ok)
        rename(tmp, path);
    else
        unlink(tmp);
}

void setMediaState(int st)
{
    if (g.mediaState == st)
        return;
    g.mediaState = st;
    char text[16];
    snprintf(text, sizeof(text), "%d\n", st);
    writeFileAtomic(kMediaStateFile, text);
    printf("CL_MEDIA_STATE %d\n", st);
}

void setNowPlaying(const char* song, const char* artist)
{
    if (!strcmp(song, g.lastSong) && !strcmp(artist, g.lastArtist))
        return;
    snprintf(g.lastSong, sizeof(g.lastSong), "%s", song);
    snprintf(g.lastArtist, sizeof(g.lastArtist), "%s", artist);
    char text[512];
    /* title, artist, "-1 0" (no queue position), as nbt_carplay and the Android Auto session write it */
    snprintf(text, sizeof(text), "%s\n%s\n-1 0\n", g.lastSong, g.lastArtist);
    writeFileAtomic(kNowPlayingFile, text);
    printf("CL_NOW_PLAYING \"%s\" / \"%s\"\n", g.lastSong, g.lastArtist);
}

/* ---- what the phone sends ------------------------------------------------------------------------------------------ */

/* The ids of newer phone builds (cl_proto.h) this code does not act on: naming them keeps the log readable, and the
 * first bytes of a payload nothing here parses are dumped, so the next step can be judged from the log. */
struct Named {
    uint32_t type;
    const char* name;
};

const Named kNamed[] = {
    {CL_MSG_TELE_STATE_CHANGE_INCOMING, "tele_incoming"},  {CL_MSG_TELE_STATE_CHANGE_OUTGOING, "tele_outgoing"},
    {CL_MSG_TELE_STATE_CHANGE_IDLE, "tele_idle"},          {CL_MSG_TELE_STATE_CHANGE_INCALLING, "tele_incalling"},
    {CL_MSG_SCREEN_ON, "screen_on"},                       {CL_MSG_SCREEN_OFF, "screen_off"},
    {CL_MSG_SCREEN_USERPRESENT, "screen_userpresent"},     {CL_MSG_FOREGROUND, "foreground"},
    {CL_MSG_BACKGROUND, "background"},                     {CL_MSG_GO_TO_DESKTOP, "go_to_desktop"},
    {CL_MSG_MODULE_STATUS, "module_status"},               {CL_MSG_GEAR_INFO, "gear_info"},
    {CL_MSG_UI_ACTION_SOUND, "ui_action_sound"},
};

const char* nameOf(uint32_t type)
{
    for (unsigned i = 0; i < sizeof(kNamed) / sizeof(kNamed[0]); ++i)
        if (kNamed[i].type == type)
            return kNamed[i].name;
    return 0;
}

/* The first max bytes of a payload as hex, at most 64. */
const char* hexOf(const uint8_t* p, size_t n, size_t max)
{
    static char text[3 * 64 + 1];
    size_t count = n < max ? n : max;
    if (count > 64)
        count = 64;
    for (size_t i = 0; i < count; ++i)
        snprintf(text + 3 * i, 4, "%02x ", p[i]);
    if (count)
        text[3 * count - 1] = 0;
    else
        text[0] = 0;
    return text;
}

void noteUnknown(const Message& m)
{
    ++g.unknown;
    if (g.unknownLogged >= 30)
        return;
    ++g.unknownLogged;
    const char* name = nameOf(m.type);
    if (name)
        printf("CL_MSG channel=%u type=%08x %s bytes=%zu\n", m.channel, m.type, name, m.size);
    else
        printf("CL_UNKNOWN channel=%u type=%08x bytes=%zu\n", m.channel, m.type, m.size);
    if (name && m.size)
        printf("CL_MSG_BODY %s %s\n", name, hexOf(m.body, m.size, 64));
}

void onCmd(const Message& m, long long now)
{
    ++g.cmd;
    switch (m.type) {
    case CL_MSG_PROTOCOL_VERSION_MATCH: {
        long status = -1;
        parseProtocolVersionMatch(m.body, m.size, status);
        printf("CL_HANDSHAKE_MATCH status=%ld\n", status);
        break;
    }
    case CL_MSG_MD_INFO: {
        char os[64], brand[64], model[64];
        long sdk = 0;
        parseDeviceInfo(m.body, m.size, os, sizeof(os), brand, sizeof(brand), model, sizeof(model), sdk);
        printf("CL_PHONE os=\"%s\" brand=\"%s\" model=\"%s\" sdk_int=%ld\n", os, brand, model, sdk);
        break;
    }
    case CL_MSG_VIDEO_ENCODER_INIT_DONE:
        g.mdWidth = g.mdHeight = g.mdFrameRate = 0;
        if (!parseVideoEncoderInitDone(m.body, m.size, g.mdWidth, g.mdHeight, g.mdFrameRate)) {
            printf("CL_VIDEO_ENCODER_INIT_DONE unreadable (%zu bytes)\n", m.size);
        } else {
            printf("CL_VIDEO_ENCODER %ux%u@%u (asked for %ux%u@%u)%s\n", g.mdWidth, g.mdHeight, g.mdFrameRate,
                   g.opt.width, g.opt.height, g.opt.frameRate,
                   (g.mdWidth != g.opt.width || g.mdHeight != g.opt.height) ? " DIFFERENT SIZE" : "");
        }
        break;
    case CL_MSG_MD_AUTHEN_RESPONSE:
        g.gotAuthenResponse = true;
        printf("CL_HANDSHAKE_AUTHEN_RESPONSE %zu bytes\n", m.size);
        break;
    case CL_MSG_MD_AUTHEN_RESULT: {
        bool ok = false;
        parseAuthenResult(m.body, m.size, ok);
        printf("CL_HANDSHAKE_AUTHEN_RESULT %s\n", ok ? "accepted" : "REFUSED");
        break;
    }
    case CL_MSG_MD_FEATURE_CONFIG_REQUEST: {
        /* The phone asked: it gets the list now, and the timer below will not send it a second time. A phone that
         * never asks (the OPPO PKT110 of this car) is served by the timer instead. See putFeatureConfig for the
         * two keys and why. */
        if (g.featureConfigSent)
            puts("CL_FEATURE_CONFIG_REQUEST (already sent, not repeated)");
        else
            putFeatureConfig("request");
        break;
    }
    case CL_MSG_MEDIA_INFO: {
        char song[192], artist[192];
        if (parseMediaInfo(m.body, m.size, song, sizeof(song), artist, sizeof(artist)))
            setNowPlaying(song, artist);
        break;
    }
    case CL_MSG_MEDIA_PROGRESS_BAR: {
        long bar = 0;
        if (parseMediaProgress(m.body, m.size, bar) && g.cmd < 40)
            printf("CL_MEDIA_PROGRESS %ld\n", bar);
        break;
    }
    case CL_MSG_NAVI_NEXT_TURN_INFO: {
        long action = 0, nextTurn = 0, total = 0, remain = 0;
        char road[128];
        if (parseNaviNextTurn(m.body, m.size, action, nextTurn, road, sizeof(road), total, remain)) {
            printf("CL_NAVI action=%ld next=%ld road=\"%s\" total=%ld remain=%ld\n", action, nextTurn, road, total,
                   remain);
            writeCarlifeNav(action, nextTurn, road, remain);
        }
        break;
    }
    case CL_MSG_CONNECT_EXCEPTION: {
        long kind = -1;
        size_t pos = 0;
        Field f;
        while (next(m.body, m.size, pos, f))
            if (f.number == CL_EXCEPTION_TYPE && f.wire == PB_VARINT)
                kind = (long)(int32_t)(uint32_t)f.num;
        printf("CL_CONNECT_EXCEPTION %ld\n", kind);
        break;
    }
    case CL_MSG_REQUEST_GO_TO_FOREGROUND: {
        /* the phone wants its picture shown: the same request nbt_knob writes for "bring it to the front" */
        const int fd = open(kShowFile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0)
            close(fd);
        puts("CL_GO_TO_FOREGROUND show request");
        break;
    }
    case CL_MSG_SCREEN_OFF:
    case CL_MSG_BACKGROUND:
        setPhoneBackground(true, now, nameOf(m.type));
        break;
    case CL_MSG_SCREEN_ON:
    case CL_MSG_SCREEN_USERPRESENT:
    case CL_MSG_FOREGROUND:
        setPhoneBackground(false, now, nameOf(m.type));
        break;
    case CL_MSG_MD_EXIT:
        puts("CL_PHONE_EXIT");
        g.exitReason = "phone_exit";
        g.exitQuietMs = now - g.lastMessageMs;
        g.exitProbes = g.probes;
        g.stop = 1;
        break;
    default:
        noteUnknown(m);
        break;
    }
    if (!g.stop && m.type == expectedFor(g.step))
        nextStep();
    (void)now;
}

void onVideo(const Message& m, long long now)
{
    if (m.type == CL_MSG_VIDEO_DATA) {
        ++g.videoData;
        if (videoFeed(g.video, m.body, m.size, now))
            g.lastPictureMs = now;
    } else if (m.type == CL_MSG_VIDEO_HEARTBEAT) {
        ++g.heartbeats;
    } else {
        noteUnknown(m);
    }
}

/* MEDIA (3) and TTS (4) differ only in the Android Auto channel they go to and in which numbers mean what. */
void onAudio(const Message& m, bool tts)
{
    const uint8_t aa = tts ? kAaGuidance : kAaMedia;
    const char* name = tts ? "tts" : "media";
    bool& playable = tts ? g.ttsPlayable : g.mediaPlayable;

    if (tts) {
        switch (m.type) {
        case CL_MSG_TTS_INIT:
        case CL_MSG_TTS_STOP:
        case CL_MSG_TTS_DATA:
            break;
        default:
            noteUnknown(m);
            return;
        }
    } else {
        switch (m.type) {
        case CL_MSG_MEDIA_INIT:
        case CL_MSG_MEDIA_STOP:
        case CL_MSG_MEDIA_PAUSE:
        case CL_MSG_MEDIA_RESUME_PLAY:
        case CL_MSG_MEDIA_SEEK_TO:
        case CL_MSG_MEDIA_DATA:
            break;
        default:
            noteUnknown(m);
            return;
        }
    }

    const uint32_t kind = m.type & 0xffff; /* 1 init, 2 stop, 3 pause / (tts) data, 4 resume, 5 seek, 6 data */
    const bool isInit = kind == 1, isStop = kind == 2;
    const bool isData = tts ? kind == 3 : kind == 6;
    const bool isPause = !tts && kind == 3, isResume = !tts && kind == 4;

    if (isInit) {
        AudioInit a;
        if (!parseAudioInit(m.body, m.size, a)) {
            /* Without a rate and a channel count there is nothing to hand to aa_media_out: it would keep the
             * previous (or the default) ones and the stream would play at the wrong speed. Silence is the honest
             * answer, and the log says why. */
            playable = false;
            printf("CL_AUDIO_%s_INIT unreadable (%zu bytes) NOT PLAYED\n", name, m.size);
            if (!tts)
                setMediaState(2);
            return;
        }
        playable = audioFormatPlayable(a.sampleFormat);
        const unsigned channels = audioChannels(a.channelConfig);
        printf("CL_AUDIO_%s_INIT rate=%u channelConfig=%u -> %u ch, sampleFormat=%u%s\n", name, a.sampleRate,
               a.channelConfig, channels, a.sampleFormat, playable ? "" : " NOT PLAYED (not 16 bit)");
        if (g.audioReady && playable)
            nbt::mediaout::onState(aa, true, a.sampleRate, channels);
        if (!tts)
            setMediaState(2);
    } else if (isStop) {
        playable = false;
        if (g.audioReady)
            nbt::mediaout::onState(aa, false, 0, 0);
        if (!tts)
            setMediaState(3);
    } else if (isData) {
        if (tts)
            ++g.ttsData;
        else
            ++g.mediaData;
        if (g.audioReady && playable)
            nbt::mediaout::onAudio(aa, m.body, m.size);
    } else if (isPause) {
        if (g.audioReady)
            nbt::mediaout::onState(aa, false, 0, 0);
        setMediaState(3);
    } else if (isResume) {
        if (g.audioReady)
            nbt::mediaout::onState(aa, true, 0, 0);
        setMediaState(2);
    }
}

void dispatch(const Message& m, long long now)
{
    switch (m.channel) {
    case CL_CH_CMD:
        onCmd(m, now);
        break;
    case CL_CH_VIDEO:
        onVideo(m, now);
        break;
    case CL_CH_MEDIA:
        onAudio(m, false);
        break;
    case CL_CH_TTS:
        onAudio(m, true);
        break;
    case CL_CH_VR:
        /* The car's microphone is not sent: hard key 0x21 makes the phone record with its own. */
        ++g.vr;
        if (g.vr <= 5)
            printf("CL_VR type=%08x bytes=%zu (ignored)\n", m.type, m.size);
        break;
    case CL_CH_CTRL:
        ++g.ctrl;
        noteUnknown(m);
        break;
    default:
        noteUnknown(m);
        break;
    }
}

/* ---- the iDrive controller ----------------------------------------------------------------------------------------- */

void sendInputLine(const char* line)
{
    /* The roller's push (nbt_knob writes K 85 1) is a play / pause, and CarLife has a message of its own for that
     * instead of a hard key code: `MSG_CMD_PAUSE_MEDIA = 0x0001800E` / `sendCmdPauseMedia()` in Baidu's vehicle library
     * (CTranRecvPackageProcess.h:82, :280). The hard key table has no play-pause entry at all (its highest key is
     * KEYCODE_MAIN 0x1E), and the mapping this project had - AAK_MEDIA_PLAY_PAUSE (85) -> CL_KEY_MEDIA (0x09) - sends
     * KEYCODE_MEDIA, which the phone reads as "open the media app", so pressing the roller did nothing (car
     * 2026-12-07: `[Wheel->AA] WHEEL_PUSH K 85` in the log, no pause on the phone).
     * 0x0001800E is HU->MD and a toggle at the phone (its own name is "pause media"), which is what the roller push
     * should do. The release (K 85 0) is ignored, as for every other key: only the press is sent. */
    unsigned code = 0;
    int value = 0;
    if (sscanf(line, "K %u %d", &code, &value) == 2 && value &&
        (code == AAK_MEDIA_PLAY_PAUSE || code == 126 || code == 127)) {
        if (!linkSend(g.link, CL_CH_CMD, CL_MSG_PAUSE_MEDIA, 0, 0)) {
            puts("CL_PAUSE_MEDIA_SEND_FAILED");
            return;
        }
        printf("CL_PAUSE_MEDIA 0x0001800e\n");
        return;
    }
    unsigned keys[16];
    const unsigned n = inputLineKeys(line, keys, sizeof(keys) / sizeof(keys[0]), g.opt.knobInvert, g.opt.knobHorizontal);
    for (unsigned i = 0; i < n && !g.stop; ++i) {
        uint8_t body[8];
        const size_t len = msgHardKeyCode(body, sizeof(body), keys[i]);
        if (!len)
            continue;
        if (!linkSend(g.link, CL_CH_CTRL, CL_MSG_TOUCH_HARD_KEY_CODE, body, len)) {
            puts("CL_KEY_SEND_FAILED");
            return;
        }
        ++g.keysSent;
        if (g.keysSent <= 20 || g.keysSent % 100 == 0)
            printf("CL_KEY 0x%02x\n", keys[i]);
    }
}

void* inputThread(void*)
{
    char buf[512];
    unsigned n = 0;
    bool skipping = false;
    /* read and write: the FIFO never reports end of file while nbt_knob is restarted */
    const int fd = open(g.opt.input, O_RDWR);
    if (fd < 0) {
        printf("CL_INPUT_OPEN_FAILED %s: %s (no keys)\n", g.opt.input, strerror(errno));
        return 0;
    }
    printf("CL_INPUT_OPEN %s\n", g.opt.input);
    while (!g.stop) {
        struct pollfd p;
        p.fd = fd;
        p.events = POLLIN;
        p.revents = 0;
        const int ready = poll(&p, 1, 200);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (ready == 0)
            continue;
        const ssize_t got = read(fd, buf + n, sizeof(buf) - 1 - n);
        if (got < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (got == 0)
            continue;
        n += (unsigned)got;
        buf[n] = 0;
        char* at = buf;
        char* end;
        while ((end = strchr(at, '\n')) != 0) {
            *end = 0;
            if (skipping)
                skipping = false; /* the end of a line that did not fit */
            else
                sendInputLine(at);
            at = end + 1;
        }
        n = (unsigned)(buf + n - at);
        memmove(buf, at, n);
        if (n >= sizeof(buf) - 1) {
            /* no line end in a full buffer: the rest of this line is skipped, the next one is read as usual */
            skipping = true;
            n = 0;
        }
    }
    close(fd);
    return 0;
}

/* ---- the loop ------------------------------------------------------------------------------------------------------- */

void advance(long long now)
{
    if (g.step < STEP_RUNNING && now - g.stepAt >= (long long)g.stepWaitMs) {
        printf("CL_HANDSHAKE_STEP_TIMEOUT %s (no answer; moving on)\n", stepName(g.step));
        nextStep();
    }
    /* The phone never asked for the feature config: send it now, so it stops keeping its own audio default. A phone
     * that did ask has already been served and featureConfigSent is true, so this never sends a second copy. */
    if (g.step == STEP_RUNNING && !g.featureConfigSent && g.featureConfigAtMs && now >= g.featureConfigAtMs) {
        g.featureConfigAtMs = 0;
        putFeatureConfig("timeout");
    }
    if (g.step == STEP_RUNNING && !g.phoneBackground && videoPollKeyFrame(g.video, now)) {
        if (sendCmd(CL_MSG_VIDEO_ENCODER_RESET, 0, 0)) {
            videoKeyFrameAsked(g.video, now);
            ++g.keyAsks;
            if (g.keyAsks <= 5)
                puts("CL_VIDEO_KEY_FRAME_ASKED");
        }
    }
}

void logStats(long long now)
{
    const double seconds = (double)(now - g.beganMs) / 1000.0;
    printf("CL_STATS %.0f s: cmd=%llu video=%llu heartbeats=%llu media=%llu tts=%llu keys=%llu unknown=%llu; "
           "picture %llu frames (%llu key, %llu dropped), %.1f kbit/s; link %llu frames, %llu refused\n",
           seconds, g.cmd, g.videoData, g.heartbeats, g.mediaData, g.ttsData, g.keysSent, g.unknown,
           g.video.frames, g.video.keyFrames, g.video.dropped,
           seconds > 0 ? (double)g.video.bytes * 8.0 / 1000.0 / seconds : 0.0, g.link.frames, g.link.refused);
}

bool loop()
{
    g.beganMs = g.lastMessageMs = g.lastPictureMs = g.nextLogMs = nowMs();
    g.lastProbeMs = g.beganMs;
    g.exitReason = "ok";
    sendStep(STEP_VERSION);

    while (!g.stop) {
        Message m;
        if (linkRecv(g.link, m)) {
            const long long now = nowMs();
            g.lastMessageMs = now;
            /* The phone said something: whatever it was (a picture, a key frame answering a probe, a media state) it
             * is alive, so the run of unanswered probes starts over. */
            g.unansweredProbes = 0;
            dispatch(m, now);
        } else if (g.link.status == LINK_BROKEN) {
            g.exitReason = "link_broken";
            g.exitQuietMs = nowMs() - g.lastMessageMs;
            g.exitProbes = g.probes;
            puts("CL_SESSION_LINK_BROKEN");
            return false;
        }
        const long long now = nowMs();
        advance(now);
        if (now >= g.nextLogMs) {
            g.nextLogMs = now + 10000;
            logStats(now);
        }
        if (g.step == STEP_RUNNING && !g.phoneBackground) {
            /* Silence is measured on real messages only. A USB read timeout is NOT a sign of life: the stack reports
             * one every 500 ms just as well for a phone that hung with the cable in (car 2026-12-08), so counting it
             * would mean never noticing a dead phone. What makes the silence safe instead is the probe below.
             * While the phone says it is in the background (setPhoneBackground), none of this runs: a backgrounded
             * CarLife app is not a dead phone, and ending its session only makes it start over. */
            const long long quiet = now - g.lastMessageMs;
            if (quiet > kSilenceProbeMs && now - g.lastProbeMs >= kSilenceProbeMs) {
                /* Ask for a key frame before drawing any conclusion. It is one small CMD message; a phone that is
                 * alive answers with a key frame (and this phone, which sends no heartbeat, then talks again), one
                 * that is not answers nothing. */
                if (g.unansweredProbes >= kUnansweredProbesMax) {
                    g.exitReason = "phone_silent";
                    g.exitQuietMs = quiet;
                    g.exitProbes = g.probes;
                    printf("CL_SESSION_PHONE_SILENT quiet %lld ms, %u probes in a row unanswered\n", quiet,
                           g.unansweredProbes);
                    return false;
                }
                g.lastProbeMs = now;
                ++g.probes;
                ++g.unansweredProbes;
                sendCmd(CL_MSG_VIDEO_ENCODER_RESET, 0, 0);
                videoKeyFrameAsked(g.video, now);
                printf("CL_SESSION_PROBE quiet %lld ms (probe %llu)\n", quiet, g.probes);
            }
            if (quiet > kPhoneSilentMs) {
                g.exitReason = "phone_silent";
                g.exitQuietMs = quiet;
                g.exitProbes = g.probes;
                printf("CL_SESSION_PHONE_SILENT quiet %lld ms, %llu probes\n", quiet, g.probes);
                return false;
            }
            if (quiet > kSilenceProbeMs && !g.silentWarnings) {
                g.silentWarnings = 1;
                printf("CL_SESSION_QUIET %lld ms without a message (probing, not ending the session)\n", quiet);
            }
            /* a handshake that went through but never produced a picture is not a session either */
            if (!g.lastPictureMs && now - g.startedMs > kNoPictureMs) {
                g.exitReason = "no_picture";
                g.exitQuietMs = quiet;
                g.exitProbes = g.probes;
                puts("CL_SESSION_NO_PICTURE");
                return false;
            }
        }
    }
    if (!g.exitReason)
        g.exitReason = g.stop ? "stopped" : "ok";
    else if (!strcmp(g.exitReason, "ok") && g.stop)
        g.exitReason = "stopped";
    return true;
}

} // namespace

/* ---- the outside ---------------------------------------------------------------------------------------------------- */

void sessionStop()
{
    g.stop = 1;
}

bool sessionRun(const Options& opt, unsigned bus, unsigned addr, unsigned vendor, unsigned product)
{
    memset(&g, 0, sizeof(g));
    g.opt = opt;
    g.step = STEP_VERSION;
    g.exitReason = "ok";
    unlink(kExitFile);

    if (!windowActive()) {
        puts("CL_SESSION_REFUSED_NO_ACCESSORY_WINDOW");
        return false;
    }
    if (!usbOpen(g.usb, bus, addr, vendor, product))
        return false;
    g.linkReady = linkInit(g.link, g.usb, 500);
    if (!g.linkReady) {
        puts("CL_SESSION_NO_LINK_BUFFER");
        return false;
    }
    videoInit(g.video);
    videoReset(g.video);
    g.videoReady = videoOpen(g.video, opt.fifo, opt.dump);
    if (!g.videoReady) {
        puts("CL_SESSION_NO_DUMP");
        return false;
    }

    if (opt.mediaOut && opt.mediaOut[0]) {
        g.audioReady = nbt::mediaout::start(opt.mediaOut);
        printf("CL_AUDIO_OUT %s: %s\n", opt.mediaOut, g.audioReady ? "open" : "FAILED (no sound)");
    }

    if (opt.input && opt.input[0]) {
        g.inputOn = pthread_create(&g.inputThread, 0, inputThread, 0) == 0;
        if (!g.inputOn)
            puts("CL_INPUT_NO_THREAD");
    }

    const bool ok = loop();

    /* Tear down what a reader on the other side has to notice. The link and the USB pipes are left alone: the input
     * thread may still be inside read() on the FIFO, and the process ends right after this anyway. */
    if (g.inputOn) {
        g.stop = 1;
        pthread_join(g.inputThread, 0);
    }
    if (g.audioReady)
        nbt::mediaout::stop();
    if (g.videoReady)
        videoClose(g.video);
    setMediaState(3);
    if (!g.exitReason || !*g.exitReason)
        g.exitReason = ok ? "ok" : "unknown";
    if (g.exitQuietMs <= 0)
        g.exitQuietMs = nowMs() - g.lastMessageMs;
    /* native_service reads this after the child ends: a phone-side end (phone_exit / no_picture) must not pull the
     * USB port, a link failure still should. */
    {
        char text[160];
        const int len = snprintf(text, sizeof(text), "reason=%s\nquiet_ms=%lld\nprobes=%llu\n",
                                 g.exitReason, g.exitQuietMs, g.exitProbes);
        const int fd = open(kExitFile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            if (len > 0 && len < (int)sizeof(text))
                (void)!write(fd, text, (size_t)len);
            close(fd);
        }
    }
    printf("CL_DROP reason=%s quiet_ms=%lld probes=%llu\n", g.exitReason, g.exitQuietMs, g.exitProbes);
    printf("CL_SESSION_END %s\n", ok ? "ok" : "failed");
    return ok;
}

} // namespace cl
