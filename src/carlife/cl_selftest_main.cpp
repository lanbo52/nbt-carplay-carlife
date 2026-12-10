/* cl_selftest_main.cpp: cl_selftest as a program, for the head unit and any other machine.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * cl_selftest.cpp exports clSelfTestPure() instead of defining main(), so that the host test
 * (analysis/carlife_selftest) can call it from a DLL it loads with ctypes. This file is what makes it a program:
 *
 *     qcc -V4.4.2,gcc_ntox86_cpp -o cl_selftest cl_selftest.cpp cl_selftest_main.cpp cl_pb.cpp cl_msg.cpp cl_video.cpp
 *
 * On the car it is the only way to run the checks against the code the QNX compiler produced. It needs no car: no
 * USB, no FIFO, no audio.
 */
#include <stdio.h>

extern "C" int clSelfTestPure(void);

int main(void)
{
    const int failures = clSelfTestPure();
    printf("cl_selftest: %s\n", failures ? "FAILED" : "ok");
    return failures ? 1 : 0;
}
