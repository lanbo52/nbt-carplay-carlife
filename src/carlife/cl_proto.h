/* cl_proto.h: the wire constants of Baidu CarLife over USB / AOA.
 *
 * Values are taken from Baidu's own head-unit library (CarLife-Vehicle-Lib, Apache-2.0, 2018):
 *   LibSource/include/CTranRecvPackageProcess.h   channel ids, message ids, hard key codes
 *   LibSource/include/CCarLifeLibWrapper.h        the payload structures
 *   LibSource/protobuf/cc/include/<name>.pb.h   the protobuf field numbers
 * and cross-checked against two independent 2026 implementations that ran on a real phone
 * (fython/wheelplay docs/CARLIFE_USB.md, jjuugk/CarPToCarL docs/archive/carlife-hijack-findings.md).
 *
 * NOT verified on a car: everything below is the protocol as documented and as observed on a phone by others.
 * See docs/CARLIFE.md for what still has to be confirmed on the head unit.
 */
#ifndef CL_PROTO_H
#define CL_PROTO_H

#include <stdint.h>

/* ---- AOA identity ------------------------------------------------------------------------------------------------
 * The phone's accessory filter matches manufacturer / model / version. AA uses "Android" / "Android Auto" / "2.0.1";
 * CarLife needs these three. */
#define CL_AOA_MANUFACTURER "Baidu"
#define CL_AOA_MODEL        "CarLife"
#define CL_AOA_DESCRIPTION  "CarLife"
#define CL_AOA_VERSION      "1.0.0"
#define CL_AOA_URI          ""
#define CL_AOA_SERIAL       "NBT-CARLIFE"

/* ---- protocol version ---------------------------------------------------------------------------------------------
 * 3.0 is the point of this project: CarLife's own version manager (CarlifeProtocolVersionInfoManager.updateVehicleVersion)
 * switches to the RSA/AES authenticated path for major == 4 or (major == 3 && minor == 2), and the phone then never
 * answers the authentication. The phone's accepted list is {1.0, 2.0, 3.0, 4.0}, so 3.0 matches and stays plaintext.
 * The flag is static in the phone and only ever set, never cleared: once a 4.x was offered, the CarLife process has to
 * be restarted before 3.0 works again. */
#define CL_PROTOCOL_MAJOR 3
#define CL_PROTOCOL_MINOR 0

/* ---- channels (CTranRecvPackageProcess.h:51-57) ------------------------------------------------------------------- */
#define CL_CH_CMD    1
#define CL_CH_VIDEO  2
#define CL_CH_MEDIA  3
#define CL_CH_TTS    4
#define CL_CH_VR     5
#define CL_CH_CTRL   6

/* ---- inner header sizes -------------------------------------------------------------------------------------------
 * CMD and CTRL carry an 8 byte header (u16 length, u16 reserved, u32 type); every other channel a 12 byte one
 * (u32 length, u32 timestamp, u32 type). The 8 byte outer header (u32 channel, u32 inner length) exists only on USB. */
#define CL_OUTER_HEAD 8
#define CL_HEAD_CMD   8
#define CL_HEAD_DATA  12

/* ---- CMD channel (1) ---------------------------------------------------------------------------------------------- */
#define CL_MSG_HU_PROTOCOL_VERSION        0x00018001u /* -> CarlifeProtocolVersion{major=1,minor=2}          HU->MD */
#define CL_MSG_PROTOCOL_VERSION_MATCH     0x00010002u /* -> CarlifeProtocolVersionMatchStatus{matchStatus=1} MD->HU */
#define CL_MSG_HU_INFO                    0x00018003u /* -> CarlifeDeviceInfo                                HU->MD */
#define CL_MSG_MD_INFO                    0x00010004u /* -> CarlifeDeviceInfo                                MD->HU */
#define CL_MSG_HU_BT_PAIR_INFO            0x00018005u
#define CL_MSG_VIDEO_ENCODER_INIT         0x00018007u /* -> CarlifeVideoEncoderInit{w,h,fps}                 HU->MD */
#define CL_MSG_VIDEO_ENCODER_INIT_DONE    0x00010008u /* -> CarlifeVideoEncoderInitDone{w,h,fps}             MD->HU */
#define CL_MSG_VIDEO_ENCODER_START        0x00018009u /* empty                                               HU->MD */
#define CL_MSG_VIDEO_ENCODER_PAUSE        0x0001800Au /* empty                                               HU->MD */
#define CL_MSG_VIDEO_ENCODER_RESET        0x0001800Bu /* empty: ask for a fresh key frame                    HU->MD */
#define CL_MSG_VIDEO_ENCODER_FPS_CHANGE   0x0001800Cu /* -> CarlifeVideoEncoderFrameRateChange{fps}          HU->MD */
#define CL_MSG_VIDEO_ENCODER_FPS_DONE     0x0001000Du
#define CL_MSG_PAUSE_MEDIA                0x0001800Eu
#define CL_MSG_CAR_VELOCITY               0x0001800Fu
#define CL_MSG_CAR_GPS                    0x00018010u
#define CL_MSG_NAVI_NEXT_TURN_INFO        0x00010030u /* -> CarlifeNaviNextTurnInfo                          MD->HU */
#define CL_MSG_CAR_DATA_SUBSCRIBE         0x00010031u
#define CL_MSG_MEDIA_INFO                 0x00010035u /* -> CarlifeMediaInfoList                             MD->HU */
#define CL_MSG_MEDIA_PROGRESS_BAR         0x00010036u /* -> CarlifeMediaProgressBar{progressBar}            MD->HU */
#define CL_MSG_CONNECT_EXCEPTION          0x00010037u /* -> CarlifeConnectException{exceptionType}           MD->HU */
#define CL_MSG_REQUEST_GO_TO_FOREGROUND   0x00010038u /* empty: the phone wants its picture shown            MD->HU */
#define CL_MSG_NAVI_ASSITANTGUIDE_INFO    0x00010047u
#define CL_MSG_HU_AUTHEN_REQUEST          0x00018048u /* -> CarlifeAuthenRequest{randomValue}                HU->MD */
#define CL_MSG_MD_AUTHEN_RESPONSE         0x00010049u /* -> CarlifeAuthenResponse{encryptValue}              MD->HU */
#define CL_MSG_HU_AUTHEN_RESULT           0x0001804Au /* -> CarlifeAuthenResult{authenResult}                HU->MD */
#define CL_MSG_MD_AUTHEN_RESULT           0x0001004Bu /* -> CarlifeAuthenResult{authenResult}                MD->HU */
#define CL_MSG_GO_TO_FOREGROUND_RESPONSE  0x0001004Cu
#define CL_MSG_MD_FEATURE_CONFIG_REQUEST  0x00010051u
#define CL_MSG_HU_FEATURE_CONFIG_RESPONSE 0x00018052u
#define CL_MSG_ERROR_CODE                 0x00018055u
#define CL_MSG_MD_EXIT                    0x00010059u /* empty: the phone ends the session                    MD->HU */

/* ---- CMD channel, newer phone builds (not in the 2018 library) ---------------------------------------------------
 * Source: Doris-duo/CarLife-MD-Lib (2026), CTranRecvPackageProcess.h of a newer port of Baidu's vehicle library; the
 * car confirmed three of them on 2026-12-06 (screen_on, foreground, module_status). All are MD->HU and none of them
 * asks for an answer: the phone sent them right after the authentication and then waited for the video encoder init.
 * This code only names them in the log (cl_session.cpp, nameOf); it does not act on them. */
#define CL_MSG_TELE_STATE_CHANGE_INCOMING 0x00010014u /* empty: a call comes in                               MD->HU */
#define CL_MSG_TELE_STATE_CHANGE_OUTGOING  0x00010015u /* empty                                               MD->HU */
#define CL_MSG_TELE_STATE_CHANGE_IDLE      0x00010016u /* empty                                               MD->HU */
#define CL_MSG_TELE_STATE_CHANGE_INCALLING 0x00010017u /* empty                                               MD->HU */
#define CL_MSG_SCREEN_ON                   0x00010018u /* empty: the phone's screen is on                     MD->HU */
#define CL_MSG_SCREEN_OFF                  0x00010019u /* empty                                               MD->HU */
#define CL_MSG_SCREEN_USERPRESENT          0x0001001Au /* empty                                               MD->HU */
#define CL_MSG_FOREGROUND                  0x0001001Bu /* empty: the phone's app came to the front             MD->HU */
#define CL_MSG_BACKGROUND                  0x0001001Cu /* empty                                               MD->HU */
#define CL_MSG_GO_TO_DESKTOP               0x00010021u /* empty                                               MD->HU */
#define CL_MSG_MODULE_STATUS               0x00010026u /* -> module status list (44 bytes on the car)          MD->HU */
#define CL_MSG_GEAR_INFO                   0x00010029u /* -> gear                                              MD->HU */
#define CL_MSG_UI_ACTION_SOUND             0x00010039u /* empty: a sound for a UI action                       MD->HU */

/* ---- VIDEO channel (2) --------------------------------------------------------------------------------------------
 * Both messages are MD->HU. The heartbeat is the phone's, not ours: the 2018 library only ever registers a receive
 * callback for it (CTranRecvPackageProcess.h:436-438, "video channel [MD->HU]") and has no send function, so the car
 * does not send one and instead treats a received heartbeat as the phone being alive.
 * The payload of VIDEO_DATA is H.264; whether it carries start codes or length prefixes is not stated anywhere in the
 * library (it hands the bytes over untouched), so cl_video detects it. */
#define CL_MSG_VIDEO_DATA      0x00020001u /* one access unit (usually) of H.264                       MD->HU */
#define CL_MSG_VIDEO_HEARTBEAT 0x00020002u /* empty; the phone's liveness sign                         MD->HU */

/* ---- MEDIA channel (3) -------------------------------------------------------------------------------------------- */
#define CL_MSG_MEDIA_INIT         0x00030001u /* -> CarlifeMusicInit{sampleRate=1,channelConfig=2,sampleFormat=3} MD->HU */
#define CL_MSG_MEDIA_STOP         0x00030002u
#define CL_MSG_MEDIA_PAUSE        0x00030003u
#define CL_MSG_MEDIA_RESUME_PLAY  0x00030004u
#define CL_MSG_MEDIA_SEEK_TO      0x00030005u
#define CL_MSG_MEDIA_DATA         0x00030006u /* PCM                                                             MD->HU */

/* ---- TTS channel (4) ---------------------------------------------------------------------------------------------- */
#define CL_MSG_TTS_INIT 0x00040001u /* -> CarlifeTTSInit, same fields as CarlifeMusicInit  MD->HU */
#define CL_MSG_TTS_STOP 0x00040002u
#define CL_MSG_TTS_DATA 0x00040003u /* PCM                                             MD->HU */

/* ---- VR channel (5): the car's microphone to the phone ------------------------------------------------------------ */
#define CL_MSG_VR_MIC_DATA 0x00058001u /* PCM, the only message of this channel the head unit sends  HU->MD */
#define CL_MSG_VR_INIT      0x00050002u /* MD->HU: not used here, the phone's own microphone is used */
#define CL_MSG_VR_DATA      0x00050003u
#define CL_MSG_VR_STOP      0x00050004u

/* ---- CTRL channel (6): touch and hard keys ------------------------------------------------------------------------ */
#define CL_MSG_TOUCH_ACTION        0x00068001u /* -> CarlifeTouchAction{action=1,x=2,y=3}          HU->MD */
#define CL_MSG_TOUCH_ACTION_DOWN   0x00068002u /* -> CarlifeTouchSinglePoint{x=1,y=2}               HU->MD */
#define CL_MSG_TOUCH_ACTION_UP     0x00068003u
#define CL_MSG_TOUCH_ACTION_MOVE   0x00068004u
#define CL_MSG_TOUCH_SINGLE_CLICK  0x00068005u
#define CL_MSG_TOUCH_DOUBLE_CLICK  0x00068006u
#define CL_MSG_TOUCH_LONG_PRESS    0x00068007u
#define CL_MSG_TOUCH_HARD_KEY_CODE 0x00068008u /* -> CarlifeCarHardKeyCode{keycode=1}               HU->MD */

/* ---- hard key codes (CTranRecvPackageProcess.h:207-238) ----------------------------------------------------------- */
#define CL_KEY_HOME             0x01
#define CL_KEY_PHONE_CALL       0x02
#define CL_KEY_PHONE_END        0x03
#define CL_KEY_PHONE_END_MUTE   0x04
#define CL_KEY_HFP              0x05
#define CL_KEY_SELECTOR_NEXT    0x06
#define CL_KEY_SELECTOR_PREV    0x07
#define CL_KEY_SETTING          0x08
#define CL_KEY_MEDIA            0x09
#define CL_KEY_RADIO            0x0A
#define CL_KEY_NAVI             0x0B
#define CL_KEY_SRC              0x0C
#define CL_KEY_MODE             0x0D
#define CL_KEY_BACK             0x0E
#define CL_KEY_SEEK_SUB         0x0F
#define CL_KEY_SEEK_ADD         0x10
#define CL_KEY_VOLUME_SUB       0x11
#define CL_KEY_VOLUME_ADD       0x12
#define CL_KEY_MUTE             0x13
#define CL_KEY_OK               0x14
#define CL_KEY_MOVE_LEFT        0x15
#define CL_KEY_MOVE_RIGHT       0x16
#define CL_KEY_MOVE_UP          0x17
#define CL_KEY_MOVE_DOWN        0x18
#define CL_KEY_MOVE_UP_LEFT     0x19
#define CL_KEY_MOVE_UP_RIGHT    0x1A
#define CL_KEY_MOVE_DOWN_LEFT   0x1B
#define CL_KEY_MOVE_DOWN_RIGHT  0x1C
#define CL_KEY_TEL              0x1D
#define CL_KEY_MAIN             0x1E
/* Not in the 2018 library; reported by a 2026 implementation from a newer SDK. Sending it makes the phone start its
 * own voice recognition with its own microphone, so no VR audio has to go back. Unverified here. */
#define CL_KEY_VR_START         0x21
#define CL_KEY_VR_STOP          0x22

/* ---- Android Auto key codes nbt_knob writes into input.fifo (knob/ref/aa_keys.hpp) -------------------------------- */
#define AAK_HOME           3
#define AAK_BACK           4
#define AAK_CALL           5
#define AAK_DPAD_UP        19
#define AAK_DPAD_DOWN      20
#define AAK_DPAD_LEFT      21
#define AAK_DPAD_RIGHT     22
#define AAK_DPAD_CENTER    23
#define AAK_SEARCH         84
#define AAK_MEDIA_PLAY_PAUSE 85
#define AAK_MEDIA_NEXT     87
#define AAK_MEDIA_PREV     88
#define AAK_ROTARY         65536
#define AAK_MEDIA          65537
#define AAK_NAVIGATION     65538
#define AAK_TEL            65540

/* ---- protobuf field numbers --------------------------------------------------------------------------------------- */
/* CarlifeDeviceInfo: the phone parses this strictly, a wrong field number makes it reset the connection silently.
 * Field numbers are those of the 2018 library (CarlifeDeviceInfoProto.pb.h), which does have cpu_abi2 = 6; the
 * reference head unit (CTranRecvPackageProcess.cpp:1657-1681) sets every one of these except `device` (7).
 * carlifeversion (24) is not in the 2018 proto at all: it comes from a newer phone build. An unknown field is skipped
 * by a protobuf parser, so it is harmless to send and harmless to leave out; this project leaves it out. */
#define CL_DI_OS 1
#define CL_DI_BOARD 2
#define CL_DI_BOOTLOADER 3
#define CL_DI_BRAND 4
#define CL_DI_CPU_ABI 5
#define CL_DI_CPU_ABI2 6
#define CL_DI_DEVICE 7
#define CL_DI_DISPLAY 8
#define CL_DI_FINGERPRINT 9
#define CL_DI_HARDWARE 10
#define CL_DI_HOST 11
#define CL_DI_CID 12
#define CL_DI_MANUFACTURER 13
#define CL_DI_MODEL 14
#define CL_DI_PRODUCT 15
#define CL_DI_SERIAL 16
#define CL_DI_CODENAME 17
#define CL_DI_INCREMENTAL 18
#define CL_DI_RELEASE 19
#define CL_DI_SDK 20
#define CL_DI_SDK_INT 21
#define CL_DI_TOKEN 22
#define CL_DI_BTADDRESS 23
#define CL_DI_CARLIFE_VERSION 24

/* CarlifeNaviNextTurnInfo */
#define CL_NAV_ACTION 1
#define CL_NAV_NEXT_TURN 2
#define CL_NAV_ROAD_NAME 3
#define CL_NAV_TOTAL_DISTANCE 4
#define CL_NAV_REMAIN_DISTANCE 5
#define CL_NAV_TIME 6

/* CarlifeMediaInfo / CarlifeMediaInfoList */
#define CL_MEDIALIST_CNT 1
#define CL_MEDIALIST_INFO 2
#define CL_MEDIA_SOURCE 1
#define CL_MEDIA_SONG 2
#define CL_MEDIA_ARTIST 3
#define CL_MEDIA_ALBUM 4
#define CL_MEDIA_ALBUM_ART 5
#define CL_MEDIA_DURATION 6
#define CL_MEDIA_PLAYLIST_NUM 7
#define CL_MEDIA_SONG_ID 8
#define CL_MEDIA_MODE 9

/* CarlifeMediaProgressBar: one field only, in the 2018 library (CarlifeMediaProgressBarProto.pb.h:100 and
 * CTranRecvPackageProcess.cpp:1302). There is no duration field, so a progress bar cannot be turned into a position /
 * duration pair; the unit is not documented either. */
#define CL_PROGRESS_BAR 1

/* CarlifeProtocolVersion / CarlifeProtocolVersionMatchStatus */
#define CL_PV_MAJOR 1
#define CL_PV_MINOR 2
#define CL_PV_MATCH_STATUS 1 /* int32, not bool */

/* CarlifeAuthenRequest / CarlifeAuthenResponse / CarlifeAuthenResult */
#define CL_AUTHEN_RANDOM_VALUE 1 /* string */
#define CL_AUTHEN_ENCRYPT_VALUE 1 /* string */
#define CL_AUTHEN_RESULT 1       /* bool */

/* CarlifeFeatureConfigList / CarlifeFeatureConfig */
#define CL_FCL_CNT 1
#define CL_FCL_CONFIG 2
#define CL_FC_KEY 1   /* string */
#define CL_FC_VALUE 2 /* int32 */

/* CarlifeCarHardKeyCode / CarlifeTouchAction / CarlifeTouchSinglePoint / CarlifeVideoFrameRate */
#define CL_HARD_KEYCODE 1 /* int32 */
#define CL_TOUCH_ACTION 1
#define CL_TOUCH_X 2
#define CL_TOUCH_Y 3
#define CL_TOUCH_POINT_X 1
#define CL_TOUCH_POINT_Y 2
#define CL_FRAME_RATE 1
#define CL_EXCEPTION_TYPE 1

/* CarlifeAudioInit (CarlifeMusicInit / CarlifeTTSInit) */
#define CL_AUDIO_SAMPLE_RATE 1
#define CL_AUDIO_CHANNEL_CONFIG 2
#define CL_AUDIO_SAMPLE_FORMAT 3

/* CarlifeVideoEncoderInit / CarlifeVideoEncoderInitDone */
#define CL_VENC_WIDTH 1
#define CL_VENC_HEIGHT 2
#define CL_VENC_FRAME_RATE 3

/* ---- limits ------------------------------------------------------------------------------------------------------- */
#define CL_MAX_FRAME (2u * 1024u * 1024u) /* a single CarLife message; the 2018 library caps CMD at 40 KB and video higher */
#define CL_READ_CHUNK 65536u               /* one bulk IN read; a frame may span several */

#endif /* CL_PROTO_H */
