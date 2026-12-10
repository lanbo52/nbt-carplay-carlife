/* cl_msg.cpp: the bodies of the CarLife messages this project sends and reads (see cl_msg.h). */
#include "cl_msg.h"

#include <stdio.h>
#include <string.h>

#include "cl_pb.h"
#include "cl_proto.h"

namespace cl {

static inline size_t done(const Writer& w)
{
    return w.ok ? w.len : 0;
}

/* ---- what the head unit sends ------------------------------------------------------------------------------------- */

size_t msgProtocolVersion(uint8_t* buf, size_t cap, unsigned major, unsigned minor)
{
    Writer w;
    w.init(buf, cap);
    w.uint32(CL_PV_MAJOR, major);
    w.uint32(CL_PV_MINOR, minor);
    return done(w);
}

size_t msgVideoEncoderInit(uint8_t* buf, size_t cap, unsigned width, unsigned height, unsigned frameRate)
{
    Writer w;
    w.init(buf, cap);
    w.uint32(CL_VENC_WIDTH, width);
    w.uint32(CL_VENC_HEIGHT, height);
    w.uint32(CL_VENC_FRAME_RATE, frameRate);
    return done(w);
}

size_t msgVideoFrameRate(uint8_t* buf, size_t cap, unsigned frameRate)
{
    Writer w;
    w.init(buf, cap);
    w.uint32(CL_FRAME_RATE, frameRate);
    return done(w);
}

size_t msgAuthenRequest(uint8_t* buf, size_t cap, const char* randomValue)
{
    Writer w;
    w.init(buf, cap);
    w.string(CL_AUTHEN_RANDOM_VALUE, randomValue ? randomValue : "");
    return done(w);
}

size_t msgAuthenResult(uint8_t* buf, size_t cap, bool ok)
{
    Writer w;
    w.init(buf, cap);
    w.boolean(CL_AUTHEN_RESULT, ok);
    return done(w);
}

size_t msgHardKeyCode(uint8_t* buf, size_t cap, unsigned keycode)
{
    Writer w;
    w.init(buf, cap);
    w.uint32(CL_HARD_KEYCODE, keycode);
    return done(w);
}

size_t msgFeatureConfig(uint8_t* buf, size_t cap, const char* key, int value)
{
    const FeatureConfig one = { key, value };
    return msgFeatureConfigList(buf, cap, &one, 1);
}

size_t msgFeatureConfigList(uint8_t* buf, size_t cap, const FeatureConfig* items, size_t count)
{
    /* One CarlifeFeatureConfigList: cnt, then one CarlifeFeatureConfig {key, value} per entry. Baidu's own vehicle
     * SDK exchanges the whole set as such a list (CarLife-Android-Vehicle-V2.0 carlife-sdk/Configs.java,
     * CarlifeFeatureConfigListProto.proto). Writer::ok is false once something did not fit, so the final check
     * covers every field written. */
    if (!items || !count)
        return 0;
    uint8_t inner[128];
    Writer w;
    w.init(buf, cap);
    w.uint32(CL_FCL_CNT, (unsigned)count);
    for (size_t k = 0; k < count; ++k) {
        Writer i;
        i.init(inner, sizeof(inner));
        i.string(CL_FC_KEY, items[k].key ? items[k].key : "");
        i.int32(CL_FC_VALUE, items[k].value);
        if (!i.ok)
            return 0;
        w.sub(CL_FCL_CONFIG, i);
    }
    return w.ok ? done(w) : 0;
}

size_t msgDeviceInfo(uint8_t* buf, size_t cap)
{
    /* The values of an Android based CarLife head unit that happens to sit in a BMW: the phone was built to talk to
     * such head units, and it shows the brand / model it is connected to. The field numbers are Baidu's; the values
     * are a guess and are not verified on a phone (docs/CARLIFE.md). `device` (7) is left out, as the reference head
     * unit does. */
    Writer w;
    w.init(buf, cap);
    w.string(CL_DI_OS, "Android");
    w.string(CL_DI_BOARD, "NBT");
    w.string(CL_DI_BOOTLOADER, "unknown");
    w.string(CL_DI_BRAND, "BMW");
    w.string(CL_DI_CPU_ABI, "x86");
    w.string(CL_DI_CPU_ABI2, "");
    w.string(CL_DI_DISPLAY, "1280x480");
    w.string(CL_DI_FINGERPRINT, "BMW/NBT/NBT:4.4.2/KOT49H/1.0:user/release-keys");
    w.string(CL_DI_HARDWARE, "NBT");
    w.string(CL_DI_HOST, "nbt");
    w.string(CL_DI_CID, "");
    w.string(CL_DI_MANUFACTURER, "BMW");
    w.string(CL_DI_MODEL, "NBT");
    w.string(CL_DI_PRODUCT, "NBT");
    w.string(CL_DI_SERIAL, CL_AOA_SERIAL);
    w.string(CL_DI_CODENAME, "REL");
    w.string(CL_DI_INCREMENTAL, "1.0");
    w.string(CL_DI_RELEASE, "4.4.2");
    w.string(CL_DI_SDK, "19");
    w.uint32(CL_DI_SDK_INT, 19);
    w.string(CL_DI_TOKEN, "");
    w.string(CL_DI_BTADDRESS, "");
    return done(w);
}

/* ---- what the phone sends ----------------------------------------------------------------------------------------- */

unsigned audioChannels(unsigned channelConfig)
{
    /* 1 is mono under both readings (a count, and CHANNEL_OUT_MONO as a mask). 2 is stereo as a count; 3 is
     * CHANNEL_OUT_STEREO as a mask. Anything else is not something aa_media_out can mix, and stereo is the safer
     * guess: a mono stream read as stereo is quiet in one ear, a stereo stream read as mono is twice as fast. */
    return channelConfig == 1 ? 1u : 2u;
}

bool audioFormatPlayable(unsigned sampleFormat)
{
    /* Signed 16 bit is what aa_media_out mixes and what the car's A2I input takes, and two of the readings a phone can
     * mean by this field land on it (car 2026-12-07, OPPO PKT110):
     *   2  - Android AudioFormat.ENCODING_PCM_16BIT (what the 2018 notes assumed);
     *   16 - the bit width itself, which is what this phone sends (`CL_AUDIO_media_INIT ... sampleFormat=16`).
     *   0  - not stated, taken as 16 bit.
     * Values that really are another format (3 = ENCODING_PCM_8BIT, 4 = float, 20 = 24 bit packed) are dropped and
     * logged rather than played as noise. */
    return sampleFormat == 0 || sampleFormat == 2 || sampleFormat == 16;
}

bool parseProtocolVersionMatch(const uint8_t* body, size_t size, long& matchStatus)
{
    size_t pos = 0;
    Field f;
    bool found = false;
    while (next(body, size, pos, f)) {
        if (f.number == CL_PV_MATCH_STATUS && f.wire == PB_VARINT) {
            matchStatus = (long)(int32_t)(uint32_t)f.num;
            found = true;
        }
    }
    return found;
}

bool parseVideoEncoderInitDone(const uint8_t* body, size_t size, unsigned& width, unsigned& height,
                               unsigned& frameRate)
{
    size_t pos = 0;
    Field f;
    bool haveWidth = false, haveHeight = false, haveRate = false;
    width = height = frameRate = 0;
    while (next(body, size, pos, f)) {
        if (f.wire != PB_VARINT)
            continue;
        if (f.number == CL_VENC_WIDTH) {
            width = u32(f);
            haveWidth = true;
        } else if (f.number == CL_VENC_HEIGHT) {
            height = u32(f);
            haveHeight = true;
        } else if (f.number == CL_VENC_FRAME_RATE) {
            frameRate = u32(f);
            haveRate = true;
        }
    }
    /* All three or nothing: the caller compares the size it asked for with the size the phone chose, and a body that
     * only carried a width would print "1280x0@0" and claim a size mismatch. */
    return haveWidth && haveHeight && haveRate;
}

bool parseAuthenResult(const uint8_t* body, size_t size, bool& ok)
{
    size_t pos = 0;
    Field f;
    bool found = false;
    while (next(body, size, pos, f)) {
        if (f.number == CL_AUTHEN_RESULT && f.wire == PB_VARINT) {
            ok = flag(f);
            found = true;
        }
    }
    return found;
}

bool parseAudioInit(const uint8_t* body, size_t size, AudioInit& out)
{
    size_t pos = 0;
    Field f;
    bool haveRate = false, haveChannels = false, haveFormat = false;
    out.sampleRate = out.channelConfig = out.sampleFormat = 0;
    while (next(body, size, pos, f)) {
        if (f.wire != PB_VARINT)
            continue;
        if (f.number == CL_AUDIO_SAMPLE_RATE) {
            out.sampleRate = u32(f);
            haveRate = true;
        } else if (f.number == CL_AUDIO_CHANNEL_CONFIG) {
            out.channelConfig = u32(f);
            haveChannels = true;
        } else if (f.number == CL_AUDIO_SAMPLE_FORMAT) {
            out.sampleFormat = u32(f);
            haveFormat = true;
        }
    }
    /* The caller hands the rate and the channel count to aa_media_out, so a body that only carried one of them must
     * not be taken for a stream description: an unknown rate plays at the wrong speed. */
    return haveRate && haveChannels && haveFormat;
}

/* Copies a string field into a C string, replacing control characters (a newline in a title would break the
 * line-based files nbt_knob reads). */
static void copyText(char* out, size_t cap, const Field& f)
{
    if (!out || !cap)
        return;
    size_t n = 0;
    if (f.wire == PB_BYTES && f.data) {
        for (; n < f.size && n + 1 < cap; ++n) {
            const unsigned char c = f.data[n];
            out[n] = c < 0x20 ? ' ' : (char)c;
        }
    }
    out[n] = 0;
}

bool parseDeviceInfo(const uint8_t* body, size_t size, char* os, size_t osCap, char* brand, size_t brandCap,
                     char* model, size_t modelCap, long& sdkInt)
{
    size_t pos = 0;
    Field f;
    bool any = false;
    if (os && osCap)
        os[0] = 0;
    if (brand && brandCap)
        brand[0] = 0;
    if (model && modelCap)
        model[0] = 0;
    sdkInt = 0;
    while (next(body, size, pos, f)) {
        switch (f.number) {
        case CL_DI_OS:
            copyText(os, osCap, f);
            any = true;
            break;
        case CL_DI_BRAND:
            copyText(brand, brandCap, f);
            any = true;
            break;
        case CL_DI_MODEL:
            copyText(model, modelCap, f);
            any = true;
            break;
        case CL_DI_SDK_INT:
            if (f.wire == PB_VARINT)
                sdkInt = (long)(int32_t)(uint32_t)f.num;
            break;
        default:
            break;
        }
    }
    return any;
}

bool parseMediaInfo(const uint8_t* body, size_t size, char* song, size_t songCap, char* artist, size_t artistCap)
{
    if (song && songCap)
        song[0] = 0;
    if (artist && artistCap)
        artist[0] = 0;
    size_t pos = 0;
    Field f;
    while (next(body, size, pos, f)) {
        if (f.number != CL_MEDIALIST_INFO || f.wire != PB_BYTES)
            continue;
        /* the first entry of the list is the current track */
        size_t ipos = 0;
        Field g;
        while (next(f.data, f.size, ipos, g)) {
            if (g.number == CL_MEDIA_SONG)
                copyText(song, songCap, g);
            else if (g.number == CL_MEDIA_ARTIST)
                copyText(artist, artistCap, g);
        }
        return true;
    }
    return false;
}

bool parseMediaProgress(const uint8_t* body, size_t size, long& progressBar)
{
    size_t pos = 0;
    Field f;
    bool found = false;
    progressBar = 0;
    while (next(body, size, pos, f)) {
        if (f.number == CL_PROGRESS_BAR && f.wire == PB_VARINT) {
            progressBar = (long)(int32_t)(uint32_t)f.num;
            found = true;
        }
    }
    return found;
}

bool parseNaviNextTurn(const uint8_t* body, size_t size, long& action, long& nextTurn, char* road, size_t roadCap,
                       long& totalDistance, long& remainDistance)
{
    size_t pos = 0;
    Field f;
    bool any = false;
    action = nextTurn = totalDistance = remainDistance = 0;
    if (road && roadCap)
        road[0] = 0;
    while (next(body, size, pos, f)) {
        switch (f.number) {
        case CL_NAV_ACTION:
            action = (long)(int32_t)(uint32_t)f.num;
            any = true;
            break;
        case CL_NAV_NEXT_TURN:
            nextTurn = (long)(int32_t)(uint32_t)f.num;
            any = true;
            break;
        case CL_NAV_ROAD_NAME:
            copyText(road, roadCap, f);
            any = true;
            break;
        case CL_NAV_TOTAL_DISTANCE:
            totalDistance = (long)(int32_t)(uint32_t)f.num;
            any = true;
            break;
        case CL_NAV_REMAIN_DISTANCE:
            remainDistance = (long)(int32_t)(uint32_t)f.num;
            any = true;
            break;
        default:
            break;
        }
    }
    return any;
}

/* ---- the iDrive controller ---------------------------------------------------------------------------------------- */

unsigned hardKeyForAndroidCode(unsigned code)
{
    switch (code) {
    /* the controller */
    case AAK_HOME:
        return CL_KEY_HOME;
    case AAK_BACK:
        return CL_KEY_BACK;
    case AAK_DPAD_UP:
        return CL_KEY_MOVE_UP;
    case AAK_DPAD_DOWN:
        return CL_KEY_MOVE_DOWN;
    case AAK_DPAD_LEFT:
        return CL_KEY_MOVE_LEFT;
    case AAK_DPAD_RIGHT:
        return CL_KEY_MOVE_RIGHT;
    case AAK_DPAD_CENTER:
        return CL_KEY_OK;
    /* the steering wheel and the media keys. SEEK_ADD / SEEK_SUB are the codes Baidu's own test calls "next song" and
     * "previous song" (CarLifeLibTest.cpp:127, 309). */
    case AAK_MEDIA_NEXT:
        return CL_KEY_SEEK_ADD;
    case AAK_MEDIA_PREV:
        return CL_KEY_SEEK_SUB;
    case AAK_MEDIA_PLAY_PAUSE:
    case AAK_MEDIA:
    case 126: /* KEYCODE_MEDIA_PLAY, written by nbt_knob only in its CarPlay paths */
    case 127: /* KEYCODE_MEDIA_PAUSE */
        return CL_KEY_MEDIA;
    case AAK_NAVIGATION:
        return CL_KEY_NAVI;
    case AAK_TEL:
        return CL_KEY_TEL;
    case AAK_CALL:
    case 79: /* KEYCODE_HEADSETHOOK, which nbt_knob writes for the phone button */
        return CL_KEY_PHONE_CALL;
    case AAK_SEARCH:
        /* the voice key: 0x21 makes the phone start its own voice recognition with its own microphone, so no audio
         * has to go back (a 2026 report; not in the 2018 library, not verified here). */
        return CL_KEY_VR_START;
    default:
        return 0;
    }
}

unsigned inputLineKeys(const char* line, unsigned* keys, unsigned cap, int knobInvert, int knobHorizontal)
{
    if (!line || !keys || !cap)
        return 0;
    unsigned code = 0;
    int value = 0;
    if (sscanf(line, "R %u %d", &code, &value) == 2) {
        if (code != AAK_ROTARY)
            return 0;
        int steps = knobInvert ? -value : value;
        /* A turn to the right (a positive delta, as CarPlay's HID wheel takes it) moves down in a vertical list or
         * right in a horizontal grid. The grid is what CarLife's launcher is; the axis is a runtime choice. */
        const unsigned key = knobHorizontal
                                 ? (steps > 0 ? CL_KEY_MOVE_RIGHT : CL_KEY_MOVE_LEFT)
                                 : (steps > 0 ? CL_KEY_MOVE_DOWN : CL_KEY_MOVE_UP);
        unsigned count = steps < 0 ? (unsigned)(-steps) : (unsigned)steps;
        if (count > cap)
            count = cap;
        for (unsigned i = 0; i < count; ++i)
            keys[i] = key;
        return count;
    }
    if (sscanf(line, "K %u %d", &code, &value) != 2)
        return 0;
    if (!value)
        return 0; /* the release: a CarLife hard key code has no press and release, only the press is sent */
    const unsigned key = hardKeyForAndroidCode(code);
    if (!key)
        return 0;
    keys[0] = key;
    return 1;
}

} // namespace cl
