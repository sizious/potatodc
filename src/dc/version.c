/*
 * version.c - PotatoDC's version: "v1.000 (YYYYMMDD)", the version number
 * and the build date (POTATO_VERSION and POTATO_DATE, from the Makefile's
 * VERSION and the day of the build; the disc's IP.BIN gets the same). The
 * Makefile compiles this file on every build, so the date is always the one
 * of the build. Without the defines, __DATE__ gives the date.
 */
#include <stdio.h>
#include "version.h"

#ifndef POTATO_VERSION
#define POTATO_VERSION "0.000"
#endif

const char *potato_version(void)
{
    static char ver[32];                    /* "v1.000 (YYYYMMDD)" */
#ifdef POTATO_DATE
    if (!ver[0])
        snprintf(ver, sizeof ver, "v%s (%s)", POTATO_VERSION, POTATO_DATE);
#else
    /* __DATE__ is "Mmm dd yyyy", e.g. "Nov  1 2026" */
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int m;
    if (!ver[0])
    {
        for (m = 0; m < 12; m++)
            if (months[m * 3] == __DATE__[0] && months[m * 3 + 1] == __DATE__[1]
                && months[m * 3 + 2] == __DATE__[2])
                break;
        snprintf(ver, sizeof ver, "v%s (%.4s%02d%c%c)", POTATO_VERSION, __DATE__ + 7, m + 1,
                 __DATE__[4] == ' ' ? '0' : __DATE__[4], __DATE__[5]);
    }
#endif
    return ver;
}
