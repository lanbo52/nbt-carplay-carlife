# Baidu CarLife

<!-- SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 -->

**Car 2026-12-06 (2013 320Li GT, NBT, OPPO PKT110, Android 10):** this path runs on the head unit. `nbt_carlife` is
built with the QNX 6.5.0 toolchain, installed, started after `oneplus_native --switch-carlife`, and a session goes
through protocol 3.0, the phone's device info, the authentication, the video encoder init (**1280x480 @ 30, accepted
as asked**) and the picture: 1905 frames in the first 100 s, none dropped, about 1445 kbit/s, decoded by the car's own
hardware decoder (`nbt_decoder`: 1870 pictures, 0 errors, `window: shown`). The iDrive controller reaches the phone
too: after the DSI version fix below `nbt_knob` forwarded 248 lines (`ROTARY R 65536 +-1..3`, `PUSH K 23 1/0`) and the
session sent 228 hard keys (`keys=228`, a rotary step is `CL_KEY_MOVE_UP` / `CL_KEY_MOVE_DOWN`, the push is
`CL_KEY_OK`). Sound is **not** verified yet (the phone sent no MEDIA and no TTS in that session). [What has to be
confirmed on the car](#what-has-to-be-confirmed-on-the-car) is the list to work through from here.

Baidu CarLife as a third protocol beside Android Auto and CarPlay. It speaks CarLife over the same accessory-mode bulk
endpoints Android Auto uses, and it hands the picture to `nbt_decoder`, the sound to `nbt::mediaout`, the iDrive
controller to CarLife hard key codes and the media state to the same `/fs/ram3` files. `nbt_knob` needs no change at
all; `nbt_decoder` and the HMI plugin only learn a new `kind=carlife` value. An iPhone keeps `kind=carplay`: the phone kind
is looked at before `g_carlife`, which is a mode flag set at start and not per phone (2026-12-07).

## Use

The driver's choice since 2026-12-07 (user: CarLife only on the Android side, and it works with every phone they tried).
In accessory mode an Android phone has the same USB identity (`18d1:2d00`, or `18d1:2d01` with USB debugging on) for
Android Auto and for CarLife, so nothing on the bus can tell the two apart; the choice is made in `scripts/nbt-aa-boot.sh`,
which sets `carlife.on` in the runtime directory at every boot as long as `nbt_carlife` is installed and decoder mode is
on. Android Auto then cannot start from the package: `native_service` switches the phone with `--switch-carlife` and
starts `nbt_carlife` instead of `oneplus_native --capture-video`. Everything else stays as it is, so Android Auto can be
brought back by deleting that one `touch` line in `boot.sh` and reinstalling.

| File in `/var/opt/hmi/data/rw/NbtAndroidAutoRT` | Effect |
|---|---|
| (none: `boot.sh` sets `carlife.on` itself) | an Android phone is switched with `--switch-carlife` and taken by `nbt_carlife` (decoder mode only) |
| `decoder.off`, or `nbt_carlife` not in the package | no picture path for CarLife, and `native_service` falls back to Android Auto, as before |

CarPlay is not affected either way: it only ever sees Apple devices, and `kind=` stays `carplay` for an iPhone. Until
2026-12-07 a service in CarLife mode wrote `kind=carlife` for an iPhone too, which gave it CarLife's texts, Android Auto's
track file in the cluster list and the Android overlay width. `nbt_carlife` has to be in the package
(`installer/make_payload.py` adds it when the build produced it). The phone needs Baidu's own CarLife app; nothing from
Baidu is shipped here.

## How it works

1. `oneplus_native --switch-carlife <bus> <device>`: the same AOA `START` as for Android Auto, with Baidu's identity
   strings (`Baidu` / `CarLife` / `CarLife` / `1.0.0`) instead of Google's. The phone's accessory filter matches
   manufacturer / model / version, so with Android Auto's strings the CarLife app ignores the accessory.
2. The phone re-enumerates as `18d1:2d00` (or `2d01`, its ADB interface beside the accessory function; `native_service`
   passes that on in `NBT_AOA_PRODUCT`, which `nbt_carlife` reads). Interface 0 is the accessory function and its two
   bulk endpoints are the whole transport: every CarLife channel is multiplexed over them.
3. `nbt_carlife <bus> <device>` attaches to those endpoints and runs one session:
   - picture: H.264 out of `VIDEO_DATA` into `annexb.fifo` for `nbt_decoder`;
   - sound: CarLife's MEDIA (channel 3) and TTS (channel 4) into Android Auto's own io-amp input through
     `nbt::mediaout` (channels 9 and 8, `input_stereo_1` by default);
   - keys: lines from `input.fifo` (`nbt_knob`) as CarLife hard key codes on channel 6;
   - state: `/fs/ram3/nbt-aa-media`, `/fs/ram3/nbt-aa-nowplaying` and `/fs/ram3/nbt-aa-show`, what `nbt_knob` and the
     instrument cluster already read.

### Framing

An 8 byte outer header (`channel`, `inner length`, both big endian) and an inner header per channel: 8 bytes on CMD (1)
and CTRL (6) (`u16 length`, `u16 reserved`, `u32 type`), 12 bytes on the others (`u32 length`, `u32 timestamp`,
`u32 type`). **The outer header and the inner message go out as two bulk transfers** (`cl_link.cpp`); a real phone
answered nothing for 15 s when they were sent as one. Reads are accumulated in a buffer: one bulk read is not one frame.

### The handshake

Every step is sent without waiting for the phone. Its answer moves the handshake on at once, and a deadline moves it on
anyway, because the phone answers the version negotiation only in a short window after its engine starts.

| Step | Sent | Answer that moves on | Deadline |
|---|---|---|---|
| version | `0x00018001` protocol 3.0 | `0x00010002` match status | 1.5 s |
| head-unit info | `0x00018003` `CarlifeDeviceInfo` | `0x00010004` the phone's | 1.5 s |
| authentication | `0x00018048` random value | `0x00010049` | 1.5 s |
| authentication result | `0x0001804A` success | `0x0001004B` | 1.5 s |
| video encoder init | `0x00018007` 1280x480 @ 30 | `0x00010008` what the phone chose | 2 s |
| video encoder start | `0x00018009` empty | none | 1 s |

The authentication result is sent **only** when the phone answered the request: claiming a result nobody asked for is
a lie the phone might act on (`CL_HANDSHAKE_NO_AUTHEN_RESPONSE no result sent`, and the handshake goes on to the video
step). Protocol **3.0** is the point: Baidu's own version manager switches to the RSA/AES path for major 4, or major 3
with minor 2, and the phone then never answers the authentication; the phone's accepted list is {1.0, 2.0, 3.0, 4.0}.

On the car the phone does not send `0x0001004B` (its own authentication result) in any of the five sessions of
2026-12-06. After `0x0001804A` it sends `0x00010018` (its screen is on), `0x0001001B` (its app is in the foreground)
and `0x00010026` (its module list, 44 bytes) and then waits. None of the three asks for an answer, so the 1.5 s
deadline moves the handshake on to the video encoder init.

That wait is what the read timeout has to survive. `usbd_io()` returns `EOK` and the URB completes with
`USBD_STATUS_TIMEOUT` (`status=06000000` = `TIMEOUT | CMP_ERR`, 0 bytes, no USB error in the low 24 bits), so
`cl_usb.cpp` reports it as a timeout and `cl_link.cpp` as `LINK_TIMEOUT`, and the session goes on. Until 2026-12-06
only a wait on the condition variable counted as a timeout: every session ended with `CL_SESSION_LINK_BROKEN` at
exactly that point, and the service gave up after three attempts with a USB reset each.

With that fixed the same session goes on: two such timeouts, then the deadline, `0x00018007`, the phone's
`0x00010008` with 1280x480 @ 30 (`CL_VIDEO_ENCODER 1280x480@30 (asked for 1280x480@30)`), `0x00018009` and the first
key frame (`CL_VIDEO_FIRST_FRAME nals=3 key=1 prefixed=0`, Annex B). The phone sends no video heartbeat
(`heartbeats=0` in `CL_STATS`), so the 15 s silence check rests on the picture alone; `0x00010022` (65570, the phone's
"recording woke up" state in a 2026 report) arrives with the other statistics messages and needs no answer.

### The picture

`VIDEO_DATA` carries H.264; whether it is Annex B or length-prefixed is not stated anywhere in the 2018 library, so
`cl_video.cpp` detects it (length-prefixed first: a 4 byte length between 256 and 511 contains the bytes `00 00 01`,
which a start-code scan cuts into nonsense). Access units are split on AUD, on a non-VCL unit after a slice, and on a
slice that starts at macroblock 0; SPS and PPS are remembered and written in front of every key frame, an AUD follows
each picture. A picture is written only from the first key frame on; while the HMI page is hidden
(`/fs/ram3/nbt-aa-hidden`) nothing is written, and `0x0001800B` asks for a key frame when the picture comes back or
when nothing has arrived for 3 s.

### What is reused, what is new

| Part | Status |
|---|---|
| `nbt_decoder`: its FIFO, window, picture path and `reboot.required` | unchanged: the stream is 1280x480, the size the decoder runs with |
| `nbt_knob`, its source switching and cluster lists | unchanged: they read the state files, not the protocol |
| `nbt::mediaout` (`aa_media_out.cpp`) | unchanged: CarLife's two audio channels are mapped onto Android Auto's 9 and 8 |
| `oneplus_aoa.c` | `--switch-carlife` and a second identity string set; everything else as for Android Auto |
| `nbt_native_service.c` | `g_carlife` (set by `boot.sh` through `carlife.on` at every boot since 2026-12-07), `kind=carlife` in the state file for an Android phone, `nbt_carlife` instead of `oneplus_native` |
| `aa_entry_plugin.cpp`, `nbt_decoder.c` | `kind=carlife` maps to the Android texts / to "not CarPlay" |
| `scripts/build_qnx.py`, `build_all.py`, `installer/make_payload.py`, `nbt-aa-boot.sh` | `nbt_carlife` and `nbt_carlife_selftest` sections, payload entry, boot block |
| `src/carlife/` | new: the protocol, the framing, the picture, the session |

`nbt_carlife` is a separate binary and links none of the Android Auto core, so a CarLife problem cannot take Android
Auto down with it. In `build_qnx.py` its section is `b.run` + `SKIPPED`, like `nbt_carplay`: a compile error there
does not stop the rest of the payload.

## Where the protocol comes from

- **Baidu's own head-unit library** CarLife-Vehicle-Lib (Apache-2.0, 2018), read as the reference and not included:
  `LibSource/include/CTranRecvPackageProcess.h` (channel ids, message ids, hard key codes, the video heartbeat
  callback), `LibSource/core/CTranRecvPackageProcess.cpp` (the two-part write, the field sets, `CarlifeDeviceInfo`,
  `CarlifeMediaProgressBar`), `LibSource/protobuf/cc/include/*.pb.h` (every field number),
  `LibSource/CarLifeLibTest.cpp` (the reference head unit: 768x480 @ 30, 2 s between video init and start, the
  feature-config answer commented out).
- **Two 2026 reports of real phones**, both read and neither followed blindly:
  [fython/wheelplay `docs/CARLIFE_USB.md`](https://github.com/fython/wheelplay/blob/main/docs/CARLIFE_USB.md) (vivo
  X300 Ultra, Android 17, CarLife 8.8.4, USB probe on 2026-11-17: identity strings, `18d1:2d01`, two-part write,
  1280x720 @ 30 negotiated, touch on channel 6, `CONNECT_TYPE=2`) and
  [jjuugk/CarPToCarL `docs/archive/carlife-hijack-findings.md`](https://github.com/jjuugk/CarPToCarL/blob/main/docs/archive/carlife-hijack-findings.md)
  (Honor: protocol 3.0 against 4.x, the `CarlifeDeviceInfo` field order, the decompiled official head-unit app's
  message sequence).

- **A newer port of Baidu's vehicle library** (2026), [Doris-duo/CarLife-MD-Lib](https://github.com/Doris-duo/CarLife-MD-Lib),
  `CTranRecvPackageProcess.h`, for the message ids that are not in the 2018 library: `0x00010018` screen on,
  `0x0001001B` foreground, `0x00010026` module status, `0x00010014` to `0x00010017` telephone state, `0x00010021` go to
  desktop, `0x00010029` gear, `0x00010039` UI sound, `0x0001801D` to `0x00018020` launch modes, `0x00018028` module
  control. Only the names are used, in the log: nothing is answered.

Where the two 2026 reports and the 2018 library disagree, the code says which it follows and why; the two places are
the authentication request and the feature config, both under [Risks and open points](#risks-and-open-points).

## What has to be confirmed on the car

The log of a session is `/fs/ram3/nbt-aa-native/capture-<session>.log` (line buffered, one line as it happens). In the
order the lines appear:

| Line | What it tells |
|---|---|
| `CL_START bus= device= product= protocol=3.0 size=1280x480@30 fifo= input= audio= feature-config=1` | the session process is up |
| `CL_USB_OPEN 18d1:2d00 bus= device= bulk in= out=` | attached to the accessory function. `CL_USB_TARGET_REFUSED matches=0` instead: the phone came up as `2d01` and `NBT_AOA_PRODUCT` did not arrive, or bus / device moved |
| `CL_HANDSHAKE_SEND hu_protocol_version` then `CL_HANDSHAKE_MATCH status=1` | the phone accepted protocol 3.0. Anything but 1: it did not |
| `CL_HANDSHAKE_SEND hu_info` then `CL_PHONE os= brand= model= sdk_int=` | the phone's own info arrived and parsed |
| `CL_HANDSHAKE_SEND hu_authen_request`, `CL_HANDSHAKE_AUTHEN_RESPONSE`, `CL_HANDSHAKE_AUTHEN_RESULT accepted` | authentication went through. `CL_HANDSHAKE_NO_AUTHEN_RESPONSE no result sent`: the phone did not answer, the session goes on |
| `CL_VIDEO_REQUESTED 1280x480@30` then `CL_VIDEO_ENCODER 1280x480@30 (asked for ...)` | what the phone's encoder chose. `DIFFERENT SIZE`: `nbt_decoder` has to be told (`--rows 480` for a 1280x720 canvas, `--size` for another window), or ask the phone for another size with `--size WxH` |
| `CL_FEATURE_CONFIG_REQUEST` then `CL_FEATURE_CONFIG_SENT CONNECT_TYPE=2` | the phone asked how it is connected and was told USB |
| `CL_HANDSHAKE_DONE` | the handshake is over; from here a session that produces nothing is a failure |
| `CL_VIDEO_FIFO_WAIT` / `CL_VIDEO_FIFO_OPEN`, `CL_VIDEO_FIRST_FRAME nals= key=1 prefixed=0` | the decoder is reading and the first picture went out. `prefixed=1`: the phone sends length-prefixed NAL units |
| `CL_AUDIO_OUT input_stereo_1: open`, `CL_AUDIO_media_INIT rate=48000 channelConfig=3 -> 2 ch, sampleFormat=2` | sound. `NOT PLAYED (not 16 bit)` or `unreadable ... NOT PLAYED`: nothing is played, on purpose |
| `CL_MEDIA_STATE 2`, `CL_NOW_PLAYING "..." / "..."`, `CL_KEY 0x14` | media state, title, and the controller reaching the phone |
| `CL_STATS ...` every 10 s | counters: messages per channel, pictures, dropped, bit rate, link frames and refusals |
| `CL_SESSION_END ok` / `CL_END ok` | a clean end. `CL_END failed` (exit 3): it could not be started |

Lines that mean something is wrong:

- `CL_LINK_BAD_OUTER`, `CL_LINK_LENGTH_MISMATCH`, `CL_LINK_FRAME_TOO_LARGE` - the stream is not what the framing says.
  A bulk pipe cannot be resynchronised safely, so a bad outer header ends the session.
- `CL_VIDEO_BODY_UNREADABLE`, `CL_VIDEO_CONTINUATION_DROPPED`, `CL_VIDEO_FIRST_MB_UNREADABLE`,
  `CL_VIDEO_KEY_WITHOUT_PARAMETERS` - the phone's H.264 is not shaped the way this code expects; each is counted.
- `CL_VIDEO_FIFO_LOST` - `nbt_decoder` went away; a key frame is asked for when it comes back.
- `CL_SESSION_PHONE_SILENT` - 15 s without any message (the phone sends a video heartbeat every second).
  `CL_SESSION_NO_PICTURE` - 30 s after the handshake and still no picture.
- `CL_UNKNOWN channel= type= bytes=` - a message id this code neither knows nor names (the first 30 are logged).
  `CL_MSG channel= type= name bytes=` instead: an id of a newer phone build that is named but not acted on
  (`screen_on`, `foreground`, `module_status`, ...), with `CL_MSG_BODY` dumping the first 64 bytes of a payload nothing
  here parses.
- `CL_USB_IN_FAILED rc=0 status=06000000 bytes=0 (timeout, the link is still up)` - a read found nothing in time; the
  first five and then every 200th are logged. Without the bracket it is a real failure.
- `CL_USB_CALLBACK_TIMEOUT_ABORTING_NO_RETRY`, `CL_USB_ABORT_UNCONFIRMED_EXITING_NO_RETRY` - the USB stack did not
  confirm an abort; the process leaves without freeing anything the callback may still use (exit 6).

For a stream that can be looked at offline, start `nbt_carlife` by hand with `--dump FILE`: it writes the picture
exactly as it goes to the FIFO.

## Risks and open points

- **Authentication is a moving target.** Protocol 3.0 avoids the RSA/AES path as the 2026 reports describe it, and the
  flag that selects that path is static in the phone and only ever set: after a 4.x was offered, the CarLife process
  has to be restarted before 3.0 works again. Vendors differ; the Honor build of the report checks a head-unit
  certificate and stays silent without one.
- **The authentication request may be wrong for newer phones.** The 2018 reference head unit sends `0x00018048` and
  this project follows it; the decompiled official head-unit app of 2026 does not send it and waits for the phone's
  result instead. If a phone goes silent at that step, removing the step is the first thing to try.
- **The feature config is new and unverified.** The 2018 reference leaves the answer to `0x00010051` commented out and
  this project did the same at first; the official app of 2026 answers it, and both 2026 reports set `CONNECT_TYPE`
  (2 for USB, 5 for WiFi). `nbt_carlife` now answers `CONNECT_TYPE=2`, `--no-feature-config` turns that off. The key
  string and the value come from those reports, not from the 2018 library. `I_FRAME_INTERVAL`, which the WiFi report
  also sets, is not sent: key frames are asked for with `0x0001800B` instead.
- **1280x480 is this project's choice**, so that the decoder needs no change and no reboot to switch protocols. Baidu's
  reference asks for 768x480 and the vivo of the report got 1280x720. `CL_VIDEO_ENCODER` logs what the phone answers.
- **One `VIDEO_DATA` message is taken as one picture.** A phone that splits a picture over two messages loses the
  second half (counted, `CL_VIDEO_CONTINUATION_DROPPED`). When `first_mb_in_slice` cannot be read, the slice stays in
  its picture: breaking every multi-slice frame is worse than merging two pictures.
- **No instrument-cluster turn arrow.** `nav.state` is not written: CarLife's maneuver codes are not Android Auto's,
  and a wrong arrow is worse than none. `CL_NAVI` logs what arrives.
- **No microphone.** Hard key `0x21` makes the phone record with its own microphone, so no VR audio goes back; `0x21`
  and `0x22` are not in the 2018 library and come from a 2026 report.
- **No touch.** The touch message ids are in `cl_proto.h`, but nothing sends them: the cars this project targets have
  the iDrive controller, not a touchscreen.
- **The HMI shows the Android texts** for a CarLife session. A set of its own would mean touching the resource
  generator and all ten language files.
- **The USB layer is proven on the car, not by the host test.** `cl_usb.cpp` follows `oneplus_aoa.c`; it is compiled
  against the real `<sys/usbdi.h>` and runs on the head unit (bulk in `0x81` / out `0x01` on `18d1:2d01`, bus 0
  device 2). The host test still uses a stub header written from the calls `cl_usb.cpp` makes.
- **The accessory window test accepts a missing driver.** `windowActive()` (`cl_usb.cpp`) and `window_active()`
  (`oneplus_aoa.c`) treat `ENOENT` like `EACCES`: this head unit has no `aoap-switch` and no `devc-serusb-aoap`, so a
  path that does not exist cannot take the phone. The list is the six paths `accessory_window` covers; `io-fs-media`
  stopped being covered on 2026-11-12 and is not in it.
- **`nbt_carlife` takes its arguments in any order and allows bus 0.** `native_service` passes
  `nbt_carlife <bus> <device> --fifo ...`; the parser used to accept options only before the positional ones and
  refused bus 0, which is where this car's phone is.
- **The iDrive controller stayed `detached` until the DSI version was corrected (2026-12-06).** `nbt_knob` reported
  `link=detached` for the whole boot (`[Knob] t=30s link=detached forwarded=0 dropped=0`), so no key was sent
  (`keys=0`), while the HMI plugin did see the controller (`TerminalUI action, count 50`) and the two other DSI clients
  of `nbt_knob` (handsfreed, audio manager) attached. Cause: the interface version. This head unit's
  `MOSTSubSystemIntel.DSYSMOSTServer` attaches a client that asks for 4.0 to 4.3 and never one that asks for more
  (4.4, 4.5, 4.6, 4.7, 3.0 and 5.0 all stayed detached; the two `push 4` read from HmiMain3D belong to another
  interface), and the client defaulted to 4.4. With 4.3 it attaches, registers (`clientId=88 deviceId=0x2058`), sends
  its 8 devctrls and reads the controller (`3002`, CCS: `E5/01 C20` answers the counter Get). `most/client.cpp` now
  defaults to 4.3; `NBT_MOST_ROLE`, `NBT_MOST_MAJOR` and `NBT_MOST_MINOR` still override it (the reference car uses
  `MOSTSubSystem` 4.5). With it the knob forwarded 248 lines and the session sent 228 hard keys (`keys=228`,
  `link 238 frames, 0 refused`); the driver confirmed the picture follows the knob. After the reboot the service's own
  knob (`boot.sh` -> `native_service`) attaches the same way (`clientId=47 deviceId=0x202F`, `link up`, 574 lines
  forwarded in its first 330 s). `SELECTOR_PREV` / `SELECTOR_NEXT` (0x07 / 0x06) stay the alternative for a phone that
  does not move on `MOVE_UP` / `MOVE_DOWN`.
- **Sound: the phone put it on the Bluetooth path (found 2026-12-07).** The session of 2026-12-06 and a second one on
  2026-12-07 (installer 1.0, OPPO PKT110, 381 s) both showed `media=0 tts=0` in every `CL_STATS` line while
  `CL_MEDIA_PROGRESS` kept advancing, so the phone was playing but sent no PCM at all; `CL_AUDIO_media_INIT` never
  came, `/fs/ram3/nbt-aa-media` was never written, and no `[Source] phone plays` line appeared in `knob.log`.
  The cause is the feature-config answer: it carried `CONNECT_TYPE=2` only. Baidu's own vehicle SDK defines a second
  key for exactly this, `AUDIO_TRANSMISSION_MODE`, comment "0:carlife audio path ; 1:BT audio path"
  (`CarLife-Android-Vehicle-V2.0/carlife-sdk/src/main/java/com/baidu/carlife/sdk/Configs.java`,
  `FEATURE_CONFIG_AUDIO_TRANSMISSION_MODE`), and the SDK's sample `assets/bdcf` ships `AUDIO_TRANSMISSION_MODE=0`.
  A phone that is never told keeps its own default and can send music over Bluetooth A2DP instead of channels 3 and 4.
  The answer now sends both keys in one `CarlifeFeatureConfigList` (`msgFeatureConfigList`, `cl_session.cpp`):
  `CONNECT_TYPE=2` and `AUDIO_TRANSMISSION_MODE=0`. `cl_selftest.cpp` checks the two-entry list byte for byte
  (149 checks). Not yet car-tested on 2026-12-07: what the car must show afterwards is `CL_AUDIO_media_INIT` and
  `media>` 0 in `CL_STATS`, then `CL_MEDIA_STATE 2` and the source switching to `f6`.
- **Baidu's terms.** An in-vehicle integration has to apply for a channel number; using it yourself is a matter
  between you and Baidu. This project neither ships nor redistributes anything from Baidu.

## The self test

`src/carlife/cl_selftest.cpp` checks the pure parts against `src/carlife/vectors.h`, and
`cl_selftest_main.cpp` gives it a `main`, so `scripts/build_qnx.py` builds it as `nbt_carlife_selftest` (a test
program, not part of the payload). `vectors.h` is checked in; `scripts/carlife_vectors.py` regenerates it with the
real `google.protobuf` runtime and a real libx264 encode, and no build needs those tools.

It covers every message body byte for byte against protobuf-built vectors, the parsers (a truncated body has to be
refused, not half read), the hand-written protobuf writer and reader, the iDrive key mapping, and the NAL and
access-unit splitter against a real libx264 stream: Annex B and length-prefixed, several slices per picture, two
pictures in one message, an AUD between two slices, a continuation slice on its own, and bodies that are not H.264 at
all. 147 checks.

The framing (`cl_link.cpp`: the two transfers, short writes, a frame split over many reads, a length mismatch, a bad
outer header) and the picture writer (`videoFeed`: the FIFO, the dump file, the hidden page, the key frame polling)
need a phone and a file system to be looked at. They are tested outside the tree, 40 and 39 checks against a fake USB
device and in-memory files on a development host; that harness is not part of the repository.

`cl_session.cpp`, `nbt_carlife.cpp` and `cl_usb.cpp` need the car's threads, USB stack and audio path, so the host
test does not run them: they were compiled and type-checked against stub headers on a development host. Since
2026-12-06 they are also built with the QNX toolchain and run on the head unit (see the top of this file). The stub
`<sys/usbdi.h>` of the host test was written from the calls `cl_usb.cpp` makes, so it does not prove the real QNX API;
the car run does.

What the host test caught, all of it before any car build:

- `parseVideoEncoderInitDone` and `parseAudioInit` returned "something parsed" when only some fields were there; a
  truncated message would have printed a size of `1280x0@0` or started the sound at a rate of 0. Both now need all
  their fields, and the session checks the answer before it plays anything. The session's half of that (it ignored
  the return value) was found by reading, not by the test.
- The NAL scan looked for start codes first and cut length-prefixed bodies into nonsense whenever a 4 byte length fell
  between 256 and 511.
- "Ask for a key frame at once" was `lastKeyAskMs = 0`, which is not "never" on a clock that has only just started.
- Three in the test itself: a macro with a bracket in the wrong place, a signed value stored in an `unsigned` array,
  and two arrays with the same name.
