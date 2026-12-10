/* cl_msg.h: the bodies of the CarLife messages this project sends and reads.
 *
 * Every builder writes one complete message body (no header) into buf and returns its length, or 0 when it does not
 * fit. The field numbers come from Baidu's own .pb.h files; see cl_proto.h for which file each one is in.
 *
 * Nothing here touches USB, a FIFO or a file, so cl_selftest.cpp can check every byte of it on any machine.
 */
#ifndef CL_MSG_H
#define CL_MSG_H

#include <stddef.h>
#include <stdint.h>

namespace cl {

/* ---- what the head unit sends ------------------------------------------------------------------------------------- */

size_t msgProtocolVersion(uint8_t* buf, size_t cap, unsigned major, unsigned minor);
size_t msgVideoEncoderInit(uint8_t* buf, size_t cap, unsigned width, unsigned height, unsigned frameRate);
size_t msgVideoFrameRate(uint8_t* buf, size_t cap, unsigned frameRate);
size_t msgAuthenRequest(uint8_t* buf, size_t cap, const char* randomValue);
size_t msgAuthenResult(uint8_t* buf, size_t cap, bool ok);
size_t msgHardKeyCode(uint8_t* buf, size_t cap, unsigned keycode);
size_t msgFeatureConfig(uint8_t* buf, size_t cap, const char* key, int value);

/* One key/value pair of a CarlifeFeatureConfigList. */
struct FeatureConfig {
    const char* key;
    int value;
};

/* A whole CarlifeFeatureConfigList in one message (cnt, then one {key, value} per entry): the set the phone gets in
 * answer to its 0x00010051. Baidu's vehicle SDK keeps these in one map and syncs it as a list (carlife-sdk
 * Configs.java), so the head unit can answer with several keys at once instead of one message per key. */
size_t msgFeatureConfigList(uint8_t* buf, size_t cap, const FeatureConfig* items, size_t count);

/* The head unit's own CarlifeDeviceInfo. The 2018 reference head unit sets every field except `device`
 * (CTranRecvPackageProcess.cpp:1657-1681); the same set is sent here, with the values of an NBT.
 * carlifeversion (24) is left out: it is not in the 2018 proto and a newer phone ignores an unknown field. */
size_t msgDeviceInfo(uint8_t* buf, size_t cap);

/* ---- what the phone sends ----------------------------------------------------------------------------------------- */

struct AudioInit {
    unsigned sampleRate;
    unsigned channelConfig; /* Android AudioFormat channel mask or a plain count: not documented which */
    unsigned sampleFormat;  /* 2 = ENCODING_PCM_16BIT, 16 = the bit width itself: both mean 16 bit (car 2026-12-07) */
};

/* 1 or 2 channels, whatever channelConfig means: 1 is mono under both readings, 2 and 3 are stereo
 * (CHANNEL_OUT_STEREO is 3 as a mask, 2 as a count), anything else is taken as stereo and logged. */
unsigned audioChannels(unsigned channelConfig);

/* True when sampleFormat can be played as signed 16 bit little endian, which is all aa_media_out takes: 0 (unstated),
 * 2 (ENCODING_PCM_16BIT) and 16 (the bit width, what the OPPO of this car sends). */
bool audioFormatPlayable(unsigned sampleFormat);

bool parseProtocolVersionMatch(const uint8_t* body, size_t size, long& matchStatus);
bool parseVideoEncoderInitDone(const uint8_t* body, size_t size, unsigned& width, unsigned& height, unsigned& frameRate);
bool parseAuthenResult(const uint8_t* body, size_t size, bool& ok);
bool parseAudioInit(const uint8_t* body, size_t size, AudioInit& out);
bool parseDeviceInfo(const uint8_t* body, size_t size, char* os, size_t osCap, char* brand, size_t brandCap,
                     char* model, size_t modelCap, long& sdkInt);
bool parseMediaInfo(const uint8_t* body, size_t size, char* song, size_t songCap, char* artist, size_t artistCap);
bool parseMediaProgress(const uint8_t* body, size_t size, long& progressBar);
bool parseNaviNextTurn(const uint8_t* body, size_t size, long& action, long& nextTurn, char* road, size_t roadCap,
                       long& totalDistance, long& remainDistance);

/* ---- the iDrive controller ---------------------------------------------------------------------------------------- */

/* An Android Auto key code as nbt_knob writes it into input.fifo -> a CarLife hard key code, 0 when there is none. */
unsigned hardKeyForAndroidCode(unsigned code);

/* One line of input.fifo ("K <code> <1|0>" or "R 65536 <delta>") -> the CarLife hard key codes it stands for, in
 * order, at most cap of them. knobInvert turns the rotary around; knobHorizontal makes a turn send MOVE_LEFT/RIGHT
 * instead of MOVE_UP/DOWN. Pure, for cl_selftest.cpp. */
unsigned inputLineKeys(const char* line, unsigned* keys, unsigned cap, int knobInvert, int knobHorizontal);

} // namespace cl

#endif /* CL_MSG_H */
