/* nbt_carlife: Baidu CarLife on an NBT head unit, as a third protocol beside Android Auto and CarPlay.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 * Required Notice: Copyright (c) 2026 the NBT Android Auto contributors
 *
 * native_service starts it for a phone that is already in Android Open Accessory mode (it switched the phone with
 * oneplus_native --switch-carlife, which sends Baidu's identity strings instead of Android Auto's):
 *
 *     nbt_carlife <bus> <device> [--fifo annexb.fifo] [--input input.fifo] [--audio input_stereo_1]
 *                 [--size 1280x480] [--fps 30] [--dump FILE] [--knob-invert] [--product 2d00|2d01]
 *                 [--no-feature-config]
 *
 * It attaches to the phone's bulk endpoints and runs one session: picture into annexb.fifo for nbt_decoder, sound
 * into io-amp input_stereo_1 through aa_media_out (Android Auto's own sound path, unchanged), the iDrive controller
 * from input.fifo as CarLife hard key codes, and the media state files nbt_knob reads.
 *
 * Nothing here was run on a car: the protocol constants come from Baidu's 2018 vehicle library and from two 2026
 * reports of real phones, and docs/CARLIFE.md lists what still has to be confirmed on the head unit.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cl_proto.h"
#include "cl_session.h"

static void stopped(int)
{
    cl::sessionStop();
}

static void usage()
{
    fputs("Usage: nbt_carlife <bus> <device> [--fifo PATH] [--input PATH] [--audio ENDPOINT|--no-audio]\n"
          "                   [--size WxH] [--fps N] [--dump FILE] [--knob-invert] [--knob-axis horizontal|vertical]\n"
          "                   [--product 2d00|2d01] [--no-feature-config]\n",
          stderr);
}

/* /var/opt/hmi/data/rw/NbtAndroidAutoRT/carlife.knob-axis: "horizontal" or "vertical" (trimmed). The file lets the
 * driver switch the rotary axis on the car without repackaging; --knob-axis still wins. */
static int knobAxisFromFile()
{
    FILE* f = fopen("/var/opt/hmi/data/rw/NbtAndroidAutoRT/carlife.knob-axis", "r");
    if (!f)
        return 0;
    char b[32];
    const bool got = fgets(b, sizeof(b), f) != 0;
    fclose(f);
    if (!got)
        return 0;
    return strstr(b, "horizontal") != 0;
}

int main(int argc, char** argv)
{
    cl::Options opt;
    const char* product = getenv("NBT_AOA_PRODUCT");
    unsigned bus = 0, device = 0;
    int i;

    opt.fifo = "annexb.fifo";
    opt.input = "input.fifo";
    opt.dump = 0;
    opt.mediaOut = getenv("NBT_AA_MEDIA_OUT");
    if (!opt.mediaOut || !opt.mediaOut[0])
        opt.mediaOut = "input_stereo_1";
    /* The car's display is 1280x480 and nbt_decoder runs with --rows 480 by default (decoder.720), so a stream of
     * exactly that size needs no change in the decoder and no reboot to switch between the three protocols. Baidu's
     * own test asks for 768x480, so the size is the head unit's choice; whether the phone honours 1280x480 is not
     * verified (CL_VIDEO_ENCODER logs what it answers). */
    opt.width = 1280;
    opt.height = 480;
    opt.frameRate = 30;
    opt.knobInvert = 0;
    opt.knobHorizontal = 0;
    opt.featureConfig = 1;
    int axisSet = 0;
    if (!product || !product[0])
        product = "2d00";

    if (argc < 3) {
        usage();
        return 2;
    }
    /* The options and the two numbers in any order, as the usage line, docs/CARLIFE.md and native_service pass them:
     * "nbt_carlife <bus> <device> --fifo annexb.fifo --input input.fifo [--no-audio]" (car 2026-12-06: the parser
     * used to stop at the first number and then find no bus and device at all). */
    const char* numbers[2] = {0, 0};
    unsigned count = 0;
    for (i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const bool hasValue = i + 1 < argc;
        if (a[0] != '-') {
            if (count == 2) {
                fprintf(stderr, "nbt_carlife: unexpected argument %s\n", a);
                usage();
                return 2;
            }
            numbers[count++] = a;
            continue;
        }
        if (!strcmp(a, "--fifo") && hasValue)
            opt.fifo = argv[++i];
        else if (!strcmp(a, "--input") && hasValue)
            opt.input = argv[++i];
        else if (!strcmp(a, "--audio") && hasValue)
            opt.mediaOut = argv[++i];
        else if (!strcmp(a, "--no-audio"))
            opt.mediaOut = "";
        else if (!strcmp(a, "--dump") && hasValue)
            opt.dump = argv[++i];
        else if (!strcmp(a, "--knob-invert"))
            opt.knobInvert = 1;
        else if (!strcmp(a, "--knob-axis") && hasValue) {
            const char* v = argv[++i];
            if (!strcmp(v, "horizontal"))
                opt.knobHorizontal = 1;
            else if (!strcmp(v, "vertical"))
                opt.knobHorizontal = 0;
            else {
                fputs("nbt_carlife: --knob-axis wants horizontal or vertical\n", stderr);
                return 2;
            }
            axisSet = 1;
        }
        else if (!strcmp(a, "--no-feature-config"))
            opt.featureConfig = 0;
        else if (!strcmp(a, "--size") && hasValue) {
            unsigned w = 0, h = 0;
            if (sscanf(argv[++i], "%ux%u", &w, &h) != 2 || !w || !h) {
                fputs("nbt_carlife: --size wants WIDTHxHEIGHT, e.g. 1280x480\n", stderr);
                return 2;
            }
            opt.width = w;
            opt.height = h;
        } else if (!strcmp(a, "--fps") && hasValue) {
            const unsigned fps = (unsigned)atoi(argv[++i]);
            if (!fps || fps > 120) {
                fputs("nbt_carlife: --fps wants 1..120\n", stderr);
                return 2;
            }
            opt.frameRate = fps;
        } else if (!strcmp(a, "--product") && hasValue)
            product = argv[++i];
        else {
            fprintf(stderr, "nbt_carlife: unknown or incomplete option %s\n", a);
            usage();
            return 2;
        }
    }
    if (count != 2) {
        usage();
        return 2;
    }
    for (unsigned k = 0; k < 2; ++k)
        for (const char* p = numbers[k]; *p; ++p)
            if (*p < '0' || *p > '9') {
                fputs("nbt_carlife: bus and device must be numbers\n", stderr);
                return 2;
            }
    bus = (unsigned)atoi(numbers[0]);
    device = (unsigned)atoi(numbers[1]);
    /* Bus 0 is a real bus on the NBT (car 2026-12-06: the phone sat on bus 0, device 2); only the device number has
     * to be positive. */
    if (!device) {
        fputs("nbt_carlife: device must be a positive number\n", stderr);
        return 2;
    }
    const unsigned productId = !strcmp(product, "2d01") ? 0x2d01u : 0x2d00u;
    if (!axisSet)
        opt.knobHorizontal = knobAxisFromFile();

    setvbuf(stdout, 0, _IOLBF, 0); /* native_service's log: every line as it happens */
    signal(SIGTERM, stopped);
    signal(SIGINT, stopped);
    signal(SIGPIPE, SIG_IGN);

    printf("CL_START bus=%u device=%u product=%04x protocol=%u.%u size=%ux%u@%u fifo=%s input=%s audio=%s "
           "feature-config=%d knob-axis=%s\n",
           bus, device, productId, CL_PROTOCOL_MAJOR, CL_PROTOCOL_MINOR, opt.width, opt.height, opt.frameRate,
           opt.fifo, opt.input, opt.mediaOut && opt.mediaOut[0] ? opt.mediaOut : "none", opt.featureConfig,
           opt.knobHorizontal ? "horizontal" : "vertical");

    if (!cl::sessionRun(opt, bus, device, 0x18d1, productId)) {
        puts("CL_END failed");
        return 3;
    }
    puts("CL_END ok");
    return 0;
}
