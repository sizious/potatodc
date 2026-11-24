/* testcfg.h - what the PC test tools share: emulated time, sound and date. */
#ifndef POTATODC_TESTCFG_H
#define POTATODC_TESTCFG_H

#include "../src/core/vmu.h"

#define TEST_FPS           60       /* frames per second of emulated time */
#define TEST_AUDIO_RATE    22050    /* Hz, as on the Dreamcast */
#define TEST_AUDIO_VOLUME  8000
#define TEST_DATE          2026, 11, 15, 12, 0, 0   /* fixed, so runs repeat exactly */

/* Quartz ticks for the next frame: VMUE_QUARTZ_HZ / TEST_FPS = 546.13...,
   the remainder carried over in *frac */
static vmue_u32 test_frame_ticks(vmue_u32 *frac)
{
    vmue_u32 t;
    *frac += (vmue_u32)VMUE_QUARTZ_HZ;
    t = *frac / TEST_FPS;
    *frac -= t * TEST_FPS;
    return t;
}

#endif
