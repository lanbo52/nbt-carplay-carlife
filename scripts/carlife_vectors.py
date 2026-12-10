#!/usr/bin/env python3
"""scripts/carlife_vectors.py: golden vectors for src/carlife/cl_selftest.cpp.

SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
Required Notice: Copyright (c) 2026 the NBT Android Auto contributors

Two independent references, so the hand-written C++ is checked against something that is not itself:
  * the message bodies come from the real google.protobuf runtime, from schemas built with Baidu's field numbers
    (CarLife-Vehicle-Lib/LibSource/protobuf/cc/include/*.pb.h);
  * the H.264 comes from libx264 through PyAV, so the NAL / access unit splitter is checked against a real stream
    whose access unit boundaries are the encoder's own packets.

Writes src/carlife/vectors.h, which is checked in: the QNX build and the car do not run this. It needs
google.protobuf, PyAV (with libx264) and numpy:  python scripts/carlife_vectors.py
"""
import os
import sys

import av
import numpy as np
from google.protobuf import descriptor_pb2, descriptor_pool, message_factory

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
# Next to cl_selftest.cpp, which includes it: the header is part of the source tree, so nothing has to be generated
# before a build; this script only has to run when the vectors themselves change.
OUT = os.path.join(ROOT, "src", "carlife", "vectors.h")

# ----------------------------------------------------------------------------------------------- protobuf schemas
T_INT32 = descriptor_pb2.FieldDescriptorProto.TYPE_INT32
T_STRING = descriptor_pb2.FieldDescriptorProto.TYPE_STRING
T_BOOL = descriptor_pb2.FieldDescriptorProto.TYPE_BOOL
T_MESSAGE = descriptor_pb2.FieldDescriptorProto.TYPE_MESSAGE
L_OPTIONAL = descriptor_pb2.FieldDescriptorProto.LABEL_OPTIONAL
L_REPEATED = descriptor_pb2.FieldDescriptorProto.LABEL_REPEATED

_pool = descriptor_pool.DescriptorPool()
_file = descriptor_pb2.FileDescriptorProto()
_file.name = "cltest.proto"
_file.package = "cltest"
_file.syntax = "proto2"

# (number, name, type, label, type_name) - the numbers are Baidu's
SCHEMAS = {
    "CarlifeProtocolVersion": [(1, "majorversion", T_INT32, L_OPTIONAL, None),
                               (2, "minorversion", T_INT32, L_OPTIONAL, None)],
    "CarlifeProtocolVersionMatchStatus": [(1, "matchstatus", T_INT32, L_OPTIONAL, None)],
    "CarlifeVideoEncoderInfo": [(1, "width", T_INT32, L_OPTIONAL, None),
                                (2, "height", T_INT32, L_OPTIONAL, None),
                                (3, "framerate", T_INT32, L_OPTIONAL, None)],
    "CarlifeVideoFrameRate": [(1, "framerate", T_INT32, L_OPTIONAL, None)],
    "CarlifeAuthenRequest": [(1, "randomvalue", T_STRING, L_OPTIONAL, None)],
    "CarlifeAuthenResponse": [(1, "encryptvalue", T_STRING, L_OPTIONAL, None)],
    "CarlifeAuthenResult": [(1, "authenresult", T_BOOL, L_OPTIONAL, None)],
    "CarlifeCarHardKeyCode": [(1, "keycode", T_INT32, L_OPTIONAL, None)],
    "CarlifeFeatureConfig": [(1, "key", T_STRING, L_OPTIONAL, None),
                             (2, "value", T_INT32, L_OPTIONAL, None)],
    "CarlifeFeatureConfigList": [(1, "cnt", T_INT32, L_OPTIONAL, None),
                                 (2, "featureconfig", T_MESSAGE, L_REPEATED, ".cltest.CarlifeFeatureConfig")],
    "CarlifeMusicInit": [(1, "samplerate", T_INT32, L_OPTIONAL, None),
                         (2, "channelconfig", T_INT32, L_OPTIONAL, None),
                         (3, "sampleformat", T_INT32, L_OPTIONAL, None)],
    "CarlifeMediaInfo": [(1, "source", T_STRING, L_OPTIONAL, None),
                         (2, "song", T_STRING, L_OPTIONAL, None),
                         (3, "artist", T_STRING, L_OPTIONAL, None),
                         (4, "album", T_STRING, L_OPTIONAL, None),
                         (5, "albumart", T_STRING, L_OPTIONAL, None),
                         (6, "duration", T_INT32, L_OPTIONAL, None),
                         (7, "playlistnum", T_INT32, L_OPTIONAL, None),
                         (8, "songid", T_STRING, L_OPTIONAL, None),
                         (9, "mode", T_INT32, L_OPTIONAL, None)],
    "CarlifeMediaInfoList": [(1, "cnt", T_INT32, L_OPTIONAL, None),
                             (2, "mediainfo", T_MESSAGE, L_REPEATED, ".cltest.CarlifeMediaInfo")],
    "CarlifeMediaProgressBar": [(1, "progressbar", T_INT32, L_OPTIONAL, None)],
    "CarlifeNaviNextTurnInfo": [(1, "action", T_INT32, L_OPTIONAL, None),
                                (2, "nextturn", T_INT32, L_OPTIONAL, None),
                                (3, "roadname", T_STRING, L_OPTIONAL, None),
                                (4, "totaldistance", T_INT32, L_OPTIONAL, None),
                                (5, "remaindistance", T_INT32, L_OPTIONAL, None),
                                (6, "time", T_INT32, L_OPTIONAL, None)],
    "CarlifeConnectException": [(1, "exceptiontype", T_INT32, L_OPTIONAL, None)],
    "CarlifeDeviceInfo": [(1, "os", T_STRING, L_OPTIONAL, None),
                          (2, "board", T_STRING, L_OPTIONAL, None),
                          (3, "bootloader", T_STRING, L_OPTIONAL, None),
                          (4, "brand", T_STRING, L_OPTIONAL, None),
                          (5, "cpu_abi", T_STRING, L_OPTIONAL, None),
                          (6, "cpu_abi2", T_STRING, L_OPTIONAL, None),
                          (7, "device", T_STRING, L_OPTIONAL, None),
                          (8, "display", T_STRING, L_OPTIONAL, None),
                          (9, "fingerprint", T_STRING, L_OPTIONAL, None),
                          (10, "hardware", T_STRING, L_OPTIONAL, None),
                          (11, "host", T_STRING, L_OPTIONAL, None),
                          (12, "cid", T_STRING, L_OPTIONAL, None),
                          (13, "manufacturer", T_STRING, L_OPTIONAL, None),
                          (14, "model", T_STRING, L_OPTIONAL, None),
                          (15, "product", T_STRING, L_OPTIONAL, None),
                          (16, "serial", T_STRING, L_OPTIONAL, None),
                          (17, "codename", T_STRING, L_OPTIONAL, None),
                          (18, "incremental", T_STRING, L_OPTIONAL, None),
                          (19, "release", T_STRING, L_OPTIONAL, None),
                          (20, "sdk", T_STRING, L_OPTIONAL, None),
                          (21, "sdk_int", T_INT32, L_OPTIONAL, None),
                          (22, "token", T_STRING, L_OPTIONAL, None),
                          (23, "btaddress", T_STRING, L_OPTIONAL, None)],
}

for name, fields in SCHEMAS.items():
    m = _file.message_type.add()
    m.name = name
    for num, fname, ftype, label, tname in fields:
        f = m.field.add()
        f.number = num
        f.name = fname
        f.type = ftype
        f.label = label
        if tname:
            f.type_name = tname
_pool.Add(_file)


def msg(name, **kw):
    desc = _pool.FindMessageTypeByName("cltest." + name)
    cls = message_factory.GetMessageClass(desc)
    m = cls()
    for k, v in kw.items():
        setattr(m, k, v)
    return m.SerializeToString()


# the device info nbt_carlife sends (cl_msg.cpp msgDeviceInfo)
DEVICE_INFO = dict(
    os="Android", board="NBT", bootloader="unknown", brand="BMW", cpu_abi="x86", cpu_abi2="",
    display="1280x480", fingerprint="BMW/NBT/NBT:4.4.2/KOT49H/1.0:user/release-keys", hardware="NBT",
    host="nbt", cid="", manufacturer="BMW", model="NBT", product="NBT", serial="NBT-CARLIFE",
    codename="REL", incremental="1.0", release="4.4.2", sdk="19", sdk_int=19, token="", btaddress="")

PB = {
    "ProtocolVersion30": msg("CarlifeProtocolVersion", majorversion=3, minorversion=0),
    "ProtocolVersion10": msg("CarlifeProtocolVersion", majorversion=1, minorversion=0),
    "MatchStatus1": msg("CarlifeProtocolVersionMatchStatus", matchstatus=1),
    "VideoEncoderInit1280x480": msg("CarlifeVideoEncoderInfo", width=1280, height=480, framerate=30),
    "VideoEncoderInit768x480": msg("CarlifeVideoEncoderInfo", width=768, height=480, framerate=30),
    "VideoFrameRate30": msg("CarlifeVideoFrameRate", framerate=30),
    "AuthenRequest": msg("CarlifeAuthenRequest", randomvalue="CarLife_1.0.0"),
    "AuthenResultTrue": msg("CarlifeAuthenResult", authenresult=True),
    "AuthenResultFalse": msg("CarlifeAuthenResult", authenresult=False),
    "AuthenResponse": msg("CarlifeAuthenResponse", encryptvalue="abc"),
    "HardKeyOk": msg("CarlifeCarHardKeyCode", keycode=0x14),
    "HardKeyBack": msg("CarlifeCarHardKeyCode", keycode=0x0E),
    "HardKeyVr": msg("CarlifeCarHardKeyCode", keycode=0x21),
    "AudioInit": msg("CarlifeMusicInit", samplerate=48000, channelconfig=3, sampleformat=2),
    "MediaProgress": msg("CarlifeMediaProgressBar", progressbar=12345),
    "NaviNextTurn": msg("CarlifeNaviNextTurnInfo", action=7, nextturn=3, roadname="中山路",
                        totaldistance=1500, remaindistance=300, time=42),
    "ConnectException": msg("CarlifeConnectException", exceptiontype=2),
    "DeviceInfo": msg("CarlifeDeviceInfo", **DEVICE_INFO),
}

# the two messages with a nested / repeated message, built properly
_fc = _pool.FindMessageTypeByName("cltest.CarlifeFeatureConfig")
_fcl = _pool.FindMessageTypeByName("cltest.CarlifeFeatureConfigList")
_list = message_factory.GetMessageClass(_fcl)()
_list.cnt = 1
_one = _list.featureconfig.add()
_one.key = "FOCUS_UI"
_one.value = 1
PB["FeatureConfigFocusUi"] = _list.SerializeToString()

_mil = message_factory.GetMessageClass(_pool.FindMessageTypeByName("cltest.CarlifeMediaInfoList"))()
_mil.cnt = 1
_mi = _mil.mediainfo.add()
_mi.source = "kugou"
_mi.song = "Song title"
_mi.artist = "The artist"
_mi.album = "Album"
_mi.duration = 210000
_mi.mode = 1
PB["MediaInfoList"] = _mil.SerializeToString()

# ----------------------------------------------------------------------------------------------- H.264 from libx264
W, H = 1280, 480
codec = av.CodecContext.create("libx264", "w")
codec.width = W
codec.height = H
codec.pix_fmt = "yuv420p"
codec.framerate = 30
codec.options = {
    # several slices per picture: the access unit splitter must NOT cut between them
    "x264-params": "slices=4:slice-max-mbs=600:keyint=4:min-keyint=4:scenecut=0:rc=cqp:qp=32:bframes=0",
    "preset": "ultrafast",
}
codec.open()

packets = []
for i in range(9):
    img = np.zeros((H, W, 3), dtype=np.uint8)
    img[:, :] = (i * 25) % 256
    img[100:200, 200:400] = 255 - (i * 25) % 256
    frame = av.VideoFrame.from_ndarray(img, format="rgb24")
    for p in codec.encode(frame):
        packets.append((bytes(p), bool(p.is_keyframe)))
for p in codec.encode():
    packets.append((bytes(p), bool(p.is_keyframe)))

if not packets:
    sys.exit("libx264 produced no packets")


def find_nals(data):
    """Annex B NAL units: (offset, length, type). Independent of the C++ implementation."""
    out = []
    i = 0
    n = len(data)
    starts = []
    while i + 2 < n:
        if data[i] == 0 and data[i + 1] == 0 and data[i + 2] == 1:
            s = i
            while s > 0 and data[s - 1] == 0:
                s -= 1
            starts.append((s, i + 3))
            i += 3
        else:
            i += 1
    for k, (s, payload) in enumerate(starts):
        end = starts[k + 1][0] if k + 1 < len(starts) else n
        if end > payload:
            out.append((payload, end - payload, data[payload] & 0x1F))
    return out


def first_mb(nal):
    """first_mb_in_slice: the first ue(v) of the slice header, with emulation prevention removed.
    -1 when the value does not fit into the bytes examined, which is what the C++ returns as well."""
    rbsp = bytearray()
    zeros = 0
    for b in nal[1:]:
        if zeros >= 2 and b == 3:
            zeros = 0
            continue
        rbsp.append(b)
        zeros = zeros + 1 if b == 0 else 0
        if len(rbsp) >= 24:
            break
    if not rbsp:
        return -1
    bits = "".join(format(b, "08b") for b in rbsp)
    z = 0
    while z < len(bits) and bits[z] == "0":
        z += 1
    if z >= len(bits) or z > 24 or z + 1 + z > len(bits):
        return -1
    return (1 << z) - 1 + int(bits[z + 1:z + 1 + z] or "0", 2)


stream = b"".join(p for p, _ in packets)
au_off, au_len, au_key, au_nals, au_vcl = [], [], [], [], []
nal_type, nal_first_mb, nal_base = [], [], []
for p, key in packets:
    nals = find_nals(p)
    au_len.append(len(p))
    au_key.append(1 if key else 0)
    au_nals.append(len(nals))
    au_vcl.append(sum(1 for _, _, t in nals if 1 <= t <= 5))
    nal_base.append(len(nal_type))
    for off, ln, t in nals:
        nal_type.append(t)
        nal_first_mb.append(first_mb(p[off:off + ln]) if 1 <= t <= 5 else -1)

# offsets into the concatenated stream
au_off = []
at = 0
for p, _ in packets:
    au_off.append(at)
    at += len(p)

# a length-prefixed copy of the first three access units (4 byte lengths), to test that detection
lp = bytearray()
lp_off, lp_len = [], []
for k in range(min(3, len(packets))):
    p = packets[k][0]
    nals = find_nals(p)
    start = len(lp)
    for off, ln, t in nals:
        lp += len(p[off:off + ln]).to_bytes(4, "big")
        lp += p[off:off + ln]
    lp_off.append(start)
    lp_len.append(len(lp) - start)

# one continuation slice on its own: the second slice of the first key frame
p0 = packets[0][0]
n0 = find_nals(p0)
vcl0 = [(o, l) for o, l, t in n0 if 1 <= t <= 5]
cont = b""
cont_first_mb = -1
if len(vcl0) >= 2:
    o, l = vcl0[1]
    cont = p0[o:o + l]
    cont_first_mb = first_mb(cont)

# ----------------------------------------------------------------------------------------------- framing
def frame(channel, mtype, body, timestamp=0):
    """The complete bytes of one CarLife message on USB: outer header + inner header + body."""
    if channel in (1, 6):
        inner = len(body).to_bytes(2, "big") + b"\0\0" + mtype.to_bytes(4, "big") + body
    else:
        inner = len(body).to_bytes(4, "big") + timestamp.to_bytes(4, "big") + mtype.to_bytes(4, "big") + body
    return channel.to_bytes(4, "big") + len(inner).to_bytes(4, "big") + inner


FRAMES = {
    "CmdProtocolVersion": frame(1, 0x00018001, PB["ProtocolVersion30"]),
    "CtrlHardKeyOk": frame(6, 0x00068008, PB["HardKeyOk"]),
    "VideoDataEmpty": frame(2, 0x00020001, b"", 0x11223344),
    "MediaData": frame(3, 0x00030006, b"\x01\x02\x03\x04", 0x0000000A),
}

# ----------------------------------------------------------------------------------------------- output
def arr(name, values, ctype="unsigned"):
    if not values:
        return "static const %s %s[] = {0};\n" % (ctype, name)
    return "static const %s %s[] = {%s};\n" % (ctype, name, ",".join("%d" % v for v in values))


def bytes_arr(name, data):
    if not data:
        return "static const unsigned char %s[] = {0};\nstatic const unsigned %sLen = 0;\n" % (name, name)
    body = ",".join("0x%02x" % b for b in data)
    return "static const unsigned char %s[] = {%s};\nstatic const unsigned %sLen = %d;\n" % (
        name, body, name, len(data))


with open(OUT, "w", encoding="ascii", newline="\n") as f:
    f.write("/* generated by scripts/carlife_vectors.py - do not edit.\n"
            " * message bodies: google.protobuf %s;  H.264: libx264 %ux%u through PyAV %s.\n */\n"
            % (sys.modules["google.protobuf"].__version__, W, H, av.__version__))
    f.write("#ifndef CL_VECTORS_H\n#define CL_VECTORS_H\n\n")
    for name, data in sorted(PB.items()):
        f.write(bytes_arr("kPb" + name, data))
    for name, data in sorted(FRAMES.items()):
        f.write(bytes_arr("kFrame" + name, data))
    f.write("\n")
    f.write(bytes_arr("kH264", stream))
    f.write(arr("kH264AuOff", au_off))
    f.write(arr("kH264AuLen", au_len))
    f.write(arr("kH264AuKey", au_key))
    f.write(arr("kH264AuNals", au_nals))
    f.write(arr("kH264AuVcl", au_vcl))
    f.write(arr("kH264NalBase", nal_base))
    f.write(arr("kH264NalType", nal_type))
    # -1 means "not a slice / could not be read", so this one is signed
    f.write(arr("kH264NalFirstMb", nal_first_mb, "int"))
    f.write("#define kH264AuCount %d\n" % len(packets))
    f.write("#define kH264NalCount %d\n" % len(nal_type))
    f.write("\n")
    f.write(bytes_arr("kH264Lp", bytes(lp)))
    f.write(arr("kH264LpAuOff", lp_off))
    f.write(arr("kH264LpAuLen", lp_len))
    f.write("#define kH264LpCount %d\n" % len(lp_off))
    f.write("\n")
    f.write(bytes_arr("kContNal", cont))
    f.write("#define kContFirstMb %d\n" % cont_first_mb)
    f.write("\n#endif /* CL_VECTORS_H */\n")

print("packets (access units): %d, %d bytes" % (len(packets), len(stream)))
print("key frames: %s" % [i for i, k in enumerate(au_key) if k])
print("NAL units per AU: %s" % au_nals)
print("VCL NAL units per AU: %s" % au_vcl)
print("NAL types per AU: %s" % [[t for t in nal_type[b:b + n]]
                                for b, n in zip(nal_base, au_nals)])
print("first_mb_in_slice per VCL NAL: %s" % [[m for m, t in zip(nal_first_mb[b:b + n], nal_type[b:b + n]) if 1 <= t <= 5]
                                              for b, n in zip(nal_base, au_nals)])
print("continuation slice alone: %d bytes, first_mb=%d" % (len(cont), cont_first_mb))
print("length-prefixed copies: %d" % len(lp_off))
print("wrote %s (%d bytes)" % (OUT, os.path.getsize(OUT)))
