# Changelog

Versions are the release number of the installer payload (its `manifest.json` `version`, shown by the installer and
written to the car's `NbtAndroidAutoRT/VERSION`). Payloads built before this file said so are named after their build
date (`2026.12.07.2` and older).

- **1.6.5** - Cluster text safety for the two cases 1.6.4 exposed. `cluster.utf16` now enables UTF-16BE only when its
 first character is `1`; an empty file from the older `touch` instruction is ignored, because some 6WB clusters reject
 UTF-16BE and lose the whole guidance area. With `1`, only text that needs UTF-16 (Chinese) uses it; ASCII stays
 ISO-8859-15. A `cluster.layout=6wa` file is checked against the 6WB picture field and falls back to 6wb, so a stale
 6wa file on a full-LCD car no longer blanks it; `6wa-force` keeps the explicit 6WA override. Startup logs the chosen
 encoding (`6wb text: ISO-8859-15` / `UTF-16BE for Chinese`, `6wa text: UTF-16BE`). Payload 1.6.5, exe
 `NBT-CarPlay-CarLife-Installer-1.6.5.exe`; not car-tested.
- **1.6.4** - 6WA cluster fix: `nbt_cluster` opens the old-IC panel 1 and sends the `20E` 5/6 buffer swap; it also
 reads `NbtAndroidAutoRT/cluster.layout` (`6wa`/`6wb`) so a 6WA car does not fall back to 6WB. Car test: a temporary
 `nav.state` with TEST ROAD / 500 m / right arrow displays on the 6WA cluster. Payload 1.6.4, exe
 `NBT-CarPlay-CarLife-Installer-1.6.4.exe`; the navigation source must still write `nav.state` (OPPO Car+ does not send
 CarLife's `0x00010030`). The installer's log button now writes a read-only diagnostic ZIP directly to the Desktop:
 current/previous service logs, newest CarLife/CarPlay/decoder logs, USB and process state, connection-filtered system
 log, installed settings and the plugin XML; certificates and private keys are excluded. Parking-assistant recovery
 (car report 2026-12-10): the HMI plugin clears `nbt-aa-hidden` whenever the hold page gets the focus, even if
 `g_pdcActive` is stale, and treats every non-1 `sensors.PDCStatus` value as off. The report came from a `Multimedia`
 entry (applicationType Multimedia, application 1); ConnectedDrive (`OnlineServices`, application 7) returns to our
 page by itself and was already working. The same fix covers CarPlay and CarLife (both use the shared plugin and
 `nbt-aa-hidden`; only their key-frame recovery code differs). "Restart NBT" is fixed too: `reset_head_unit()` now
 sends the reference installer's working HSFZ packet (`00 00 00 04 00 01 F4 63 11 01`, not the old broken
 `11 01` header), handles ack / `51 01` / `7F 11 xx` / `78` responsePending, and the GUI restart goes to the gateway
 without requiring an SSH login first (field → search → stored gateway). The iDrive knob's centre is select-only
 (`DPAD_CENTER`); an extra C20 handler had also sent `PLAY_PAUSE`, so pressing the centre paused CarPlay/CarLife music.
 Removed; the steering wheel roller's C31 push still sends `PLAY_PAUSE`. The steering-wheel voice button's long press
 now fires at 0.75 s while it is still held (Siri / CarLife's voice assistant start without waiting for the release);
 the release no longer sends the key again. Head-up display: `nbt_cluster --hud` uses
 FBlock 82/02 and the old-IC layout, probes field 5 and exits when no HUD answers; `boot.sh` starts it unless
 `NbtAndroidAutoRT/hud-off` exists. HUD support is not car-tested.
- **1.6.3** — CarLife knob axis: `nbt_carlife` reads `NbtAndroidAutoRT/carlife.knob-axis`
  (`horizontal` / `vertical`). `horizontal` makes the rotary send `MOVE_LEFT`/`MOVE_RIGHT` for the launcher grid;
  `vertical` keeps the old `MOVE_UP`/`MOVE_DOWN`; `--knob-axis` overrides. Default is vertical, so without the file
  nothing changes. `MOVE_LEFT/RIGHT` on the phone's CarLife launcher and line wrapping are **not car-tested**; the
  app's focus model decides whether a row wraps. Payload 1.6.3, exe
  `NBT-CarPlay-CarLife-Installer-1.6.3.exe`.
- **1.6.2** — CarPlay cluster fix: `nbt_cluster` no longer defaults to UTF-16BE on 6WB clusters (stays ISO-8859-15,
  the form 1.2 proved); only an explicit `NbtAndroidAutoRT/cluster.utf16` file re-enables it for a 6WB cluster known
  to accept it. The low-load option and `--lowload` are removed, and every install now clears the legacy low-load
  flags (`decoder.30fps`/`decoder.800`/`cluster-off`/`gpu-watch.off`/`hold-back-off`/`decoder.novolume`/`decoder.stale`)
  so a car that had low-load on comes back to 60 fps, full resolution and cluster guidance. Payload 1.6.2, exe
  `NBT-CarPlay-CarLife-Installer-1.6.2.exe`.
- **1.6.1** — CarLife drop hardening, no normal-path change: `nbt_carlife` writes `carlife.exit` (`reason`,
  `quiet_ms`, `probes`) and logs `CL_DROP`; `SCREEN_OFF`/`BACKGROUND` pause the silence and no-picture timers
  (resumed by `SCREEN_ON`/`FOREGROUND`), and `CL_SESSION_NO_PICTURE` is 60 s instead of 30 s. `native_service` reads
  the reason and does not reset the USB port for a phone-side end (`phone_exit`) or a slow first picture
  (`no_picture`); link failures and unanswered probes keep the 1.6 reset path. Installer: fixed the `%Y` format
  crash in the version/clock check (install aborted after preflight, before any write); the low-load option and
  `--lowload` are removed, and every install clears the legacy low-load flags (30fps / 800x480 / cluster-off / ...).
  Payload 1.6.1, exe
  `NBT-CarPlay-CarLife-Installer-1.6.1.exe`.
- **1.0** — the Chinese-menu release: Android Auto is switched off by the package (`boot.sh` sets `carlife.on` at every
  boot), the iDrive entry is **CarPlay / CarLife**, and all twelve language files are Chinese whatever iDrive is set to.
  The `kind=` line in the state file keeps `carplay` for an iPhone (before, a service in CarLife mode labelled an iPhone
  `carlife`, which gave it CarLife's texts, Android Auto's track file in the cluster list and the Android overlay width).
  No other program changed: the binaries are the ones that ran on the car in 2026-12-06.
- **1.1** — CarLife sound: the phone is told where to send it. The feature config the head unit sends now carries
  `AUDIO_TRANSMISSION_MODE=0` ("carlife audio path", Baidu's own key, `FEATURE_CONFIG_AUDIO_TRANSMISSION_MODE` in
  `CarLife-Android-Vehicle-V2.0 carlife-sdk Configs.java`) next to `CONNECT_TYPE=2`, and it is sent **once at
  `CL_HANDSHAKE_DONE`** as well as in answer to a request — the OPPO PKT110 of this car never sends the request at all,
  so answering alone never reached it. `audioFormatPlayable` also accepts `sampleFormat=16`, the bit width this phone
  reports (the code only knew the enum `2`), which until now dropped the arriving PCM as "NOT PLAYED (not 16 bit)".
  Car evidence, 2026-12-07: before, 381 s of a session with `media=0 tts=0` while `CL_MEDIA_PROGRESS` ran, no
  `CL_AUDIO_media_INIT`, no `/fs/ram3/nbt-aa-media`; after, `CL_AUDIO_media_INIT rate=48000 channelConfig=2 -> 2 ch,
  sampleFormat=16`, `AA_MEDIA_OUT media stream started`, `media=1423` and rising,
  `AA_MEDIA_OUT media: in=487424 out=478208 queued=9216 dry=0`, `CL_MEDIA_STATE 2`, `/fs/ram3/nbt-aa-media` = `2`, and
  `[Source] phone plays while the source is FF` → `[Source] switch to F6 requested`. The source build then answered
  `ERROR 42` (f6 not available at that moment, the car had no main source); that last step is not resolved yet.
- **1.1 — CarLife sound gets its own path, and stops stuttering.** `f6` (Android Auto's main source, the one that plays
  io-amp `input_stereo_1`) cannot be built on this car at all: every `053 build f6` answers `ERROR 42` and the
  amplifier's connection table (fkt `C03`) only ever lists `c7` (Bluetooth) and `bb` (AUX). `b8` — the browser
  connection the project uses for prompts, which mutes the main source while it plays — builds fine
  (`build handle 0100: done`), so CarLife's media now goes over it into `input_stereo_3`. That made the music audible
  (car 2026-12-07) but it stuttered, because of two things in `aa_media_out.cpp`:
  - **`kVoiceQuietMs` was 0.** The media destination was re-decided every 50 ms; with music playing the queue never
    empties, so `now - lastVoiceMedia >= 0` was true on every pass and `g_voiceMedia` flipped **1198 times in one
    session** (logged as `media over b8 too` / `media back on the main output`, 1198 of each). Half of the music went
    to the unheard main output and half to b8 — one stutter per flip. It is 1500 ms now: a short Assistant reply keeps
    the prompt output while it lasts, and 1.5 s of real silence ends it.
  - **`bool* bbbb = (bool*)&onAa; *bbbb = false;`** forced `onAa` to false on every pass, so "the car is on another
    source" was always true. Removed; `onAa` is the real reading of `/fs/ram3/nbt-aa-source`.
  Media now also asks for `b8` itself (`m.count || m.active` while the main source is not `f6`) instead of waiting for
  a quiet moment that never comes while it plays. Car evidence after the fix, same session 45 s later: `media over b8`
  **1**, `media back on the main` **0**, `dry=0`, `queued` steady at 10624-11648, `cut=14976` unchanged (a one-off at
  stream start), `in` climbing 1,935,360 → 4,816,896, source table steady at `00 bb 04 00 b8 00`. 151 self-test checks
  pass. Only `src/carlife/` and `src/android_auto/aa_media_out.cpp` changed.
  Only `src/carlife/` changed (`cl_msg.cpp/.h`, `cl_session.cpp`, `cl_selftest.cpp`): 151 self-test checks pass.
- From here on, each release gets the next number (1.1, 1.2, ...).
- **1.1 (2026-12-07, author credit)** — the same 1.1 payload plus the author's name in two places: the installer window
  shows it at the bottom right, and the iDrive Settings page shows a grey, not selectable "作者：蓝衫" as its last line
  (text id 117, model 1017, component 850). Only `src/idrive/NbtAndroidAuto.xml`, the text resources and
  `installer/nbt_aa_installer.py` changed; no program did, so `libNbtAndroidAuto.so` and every other binary are the
  bytes of the 1.1 release.
- **1.3** — the release that puts the entry where every NBT has a menu, and makes the cluster speak Chinese.
  - **Menu entry under *Multimedia*** instead of *ConnectedDrive* (`applicationType="Multimedia"`). On many cars the
    ConnectedDrive menu is empty without BMW Online, so the entry had nowhere to show. The installer's closing hint
    follows (`多媒体 → CarPlay / CarLife`).
  - **Parking assistant fallback, 2 s** (`kPdcMenuAfterMs`): after the parking screen closes, iDrive gets 2 s to bring
    our page back by itself; only then is MENU sent, followed by the show request 900 ms later.
  - **6WA clusters and the head-up display** (upstream PR #96, `--layout auto`): the older cluster layout
    (`CIcHudComm_TF1_3`, fields 1 frame / 2 street / 3 distance / 4 unit / 5-6 picture, UTF-16BE text, filled arrows)
    is detected at start; 6WB keeps its car-verified protocol unchanged. No lane strip, distance bar or road-shield
    bitmaps on 6WA. Upstream tested F45, F49, F52.
  - **CarLife navigation in the cluster**: `CL_MSG_NAVI_NEXT_TURN_INFO` (0x10030) now writes `nav.state`, so CarLife
    gets the turn arrow, road name and distance too. The mapping is the 74-entry raw-code table recovered from the
    CarLife reference app (raw -> Amap ICON -> the direction this cluster draws); an unknown code hides the guidance
    instead of being drawn as "straight ahead". CarLife sends no lane data and no roundabout exit angle.
  - **Chinese road names on the cluster**: a string ISO-8859-15 cannot carry goes out as UTF-16BE (6WA always does).
    `NbtAndroidAutoRT/cluster.no-utf16` forces the old behaviour back if a 6WB cluster refuses it; the names then show
    as "?" instead of a broken byte. The street field is cut by display width, so a Chinese name is cut at about seven
    characters (each ideograph is two cells).
  - **The instrument cluster's overlay menu is Chinese**: 行程 / 车辆 / 隐藏 / 大字 / 备用位置 / 平均车速.
  - Changed files against 1.2: `src/idrive/aa_entry_plugin.cpp`, `src/idrive/NbtAndroidAuto.xml`,
    `src/android_auto/knob/nbt_cluster.cpp`, `src/android_auto/knob/nbt_knob.cpp`, `src/carlife/cl_session.cpp`,
    `installer/nbt_aa_installer.py`. Payload: 26 files, 5 differ from 1.2.
  - **Not car-tested.** The entry position, the 2 s fallback, the 6WA layout on this car, the CarLife code table and the
    6WB UTF-16 text all still need a car.

## Unreleased (fork valinet/nbt-android-auto)

- **Decoder mode (default):** the picture decoded with FFmpeg and shown through the car's own video path; no more lag
  when the USB sound runs, up to 60 pictures/s. Used whenever `nbt_decoder` is installed (`decoder.off` = the old path); see
  [docs/DECODER.md](docs/DECODER.md).
- **Parking assistant:** while it is on, Android Auto stays out of the way; when it closes, Android Auto comes back
  (NAV), also right after boot before the controller has been touched.
- **Decoder:** each picture is shown as soon as it has arrived, not when the next one comes (the knob reacted late in
  apps that send few pictures, such as YouTube Music).
- **Car microphone:** Google Assistant and voice search hear the car's microphone (endpoint `/output_multich_0`,
  converted to 16 kHz mono); `NBT_MIC=0` turns it off. A long press of the steering-wheel voice button starts the
  Assistant while Android Auto is on screen; a short press stays with BMW's voice control. While the Assistant
  listens and answers, another playing source (radio, Bluetooth) is muted and the answer plays in its place; BMW's voice control pauses Android Auto music and
  plays it again afterwards.
- **Calls:** a call made or answered in iDrive pauses Android Auto music; it plays again when the call ends
  (`NBT_CALL_PAUSE=0` off). iDrive's call screen, which took the screen from Android Auto, is sent back.
- **Session:** 15 s without data from the phone before a session counts as dead (was 5 s), so a short stall freezes
  the picture instead of disconnecting; pauses are logged (`AA_USB_PAUSE`).
- **Video flow control:** the phone sends video only as fast as the decoder takes it.
- **USB sound:** three 4096-byte packages queued, writer threads at a higher priority.

## 2026.11.17 (fork valinet/nbt-android-auto)

Tested on a BMW F30 with NBT. Technical details: [docs/FORK-CHANGES.md](docs/FORK-CHANGES.md).

- **Bluetooth / AUX audio fixed:** after Android Auto had run, other sources no longer stay silent until an HMI reboot
  (the decoder switched off io-nme's audio for everyone).
- **Audio source:** the phone starting playback switches the car to Android Auto's source; leaving it pauses the
  phone, returning resumes it. (With the cable setup the source is AUX, and choosing AUX brings Android Auto to the
  front.)
- **Steering wheel:** roller = next / previous, push = play / pause, only on Android Auto's source; no song skip at boot; the roller stays
  with iDrive's contact list for 4 s after the phone button.
- **Controller:** BACK and tilt left / right stay in Android Auto, also with split screen on; NAV brings Android Auto to
  the front; NAV pressed again in Android Auto switches to the phone's audio (AUX) or play / pauses it. These act only
  while a session runs.
- **Start at boot** button (on / off); the service starts right away instead of after 15 s.
- **Parking assistant:** Android Auto comes back when it closes.
- **Night mode:** Android Auto (Google Maps, Waze) goes dark when the headlights are on.
- **Android Auto sound over USB:** music, prompts and system sounds play through the car as their own source (no
  cable); NAV in Android Auto switches to it. The cable setup stays available (`media-jack`).
- **Restart system** button and `scripts/nbt_reset.py` (reboot from a laptop).
- One hold screen instead of 8; USB reads wait 8 s instead of 2 s; Bluetooth audio keeps working while Android Auto
  runs.
- Docs: [docs/WORKFLOW.md](docs/WORKFLOW.md) (commands), [docs/SSH-ACCESS-SERIAL.md](docs/SSH-ACCESS-SERIAL.md) (free
  SSH unlock over the debug serial port).

## 2026.11.10.2

Tested on the car (BMW F07 2014, OnePlus 7 Pro), including install with the installer.

- **Fewer drop-outs:** picking the "exit" icon in the Android Auto rail no longer ends the session ("connected but
  nothing works"); the projection is handed back to the phone after half a second.
- **Clean session end:** before stopping, the service now says goodbye to the phone (ByeBye). After a service restart
  the phone no longer stays stuck until Android Auto is force-stopped.
- **No false "replug the phone":** a session that ran for at least a minute no longer counts as a failed attempt.
- **More reliable menu entry:** the plugin sends at most one hold command per second (two commands 50 ms apart in the
  middle of an iDrive page animation were ignored).
- **Cluster:** smoother road shields and digits (anti-aliased), distances like "5.4" show correctly (the cluster font
  has no comma), the distance bar appears only below 1 km.
- **Diagnostics:** the restart snapshot now includes the session, decoder and video logs of the current boot.
- Fix: updating `nbt_cluster` while it was running failed ("Resource busy").
- Investigated and documented, not shipped: hardware decoding (`-wd 1`, more delay) and a map picture in the cluster
  (the 6WB cluster shows bitmaps only in the top line), see `docs/CLUSTER-HUDTERMINAL.md`.

## 2026.11.09

First release candidate: wired Android Auto with hardware video, iDrive controller, menu entry with autostart, cluster
turn-by-turn guidance, installer for Windows and Python.
