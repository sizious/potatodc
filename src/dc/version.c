/*
 * version.c - PotatoDC's version: "Ver. YYYYMMDD", the build date (as in
 * the Intro Collection's menu). The Makefile compiles this file on every
 * build, so the date is always the one of the build.
 */
#include "version.h"

const char *potato_version(void)
{
    /* __DATE__ is "Mmm dd yyyy", e.g. "Nov  1 2026" */
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    static char ver[16];                    /* "Ver. YYYYMMDD" */
    int m;

    if (ver[0])
        return ver;
    for (m = 0; m < 12; m++)
        if (months[m * 3] == __DATE__[0] && months[m * 3 + 1] == __DATE__[1]
            && months[m * 3 + 2] == __DATE__[2])
            break;
    m++;
    ver[0] = 'V'; ver[1] = 'e'; ver[2] = 'r'; ver[3] = '.'; ver[4] = ' ';
    ver[5] = __DATE__[7]; ver[6] = __DATE__[8]; ver[7] = __DATE__[9]; ver[8] = __DATE__[10];
    ver[9] = (char)('0' + m / 10);
    ver[10] = (char)('0' + m % 10);
    ver[11] = __DATE__[4] == ' ' ? '0' : __DATE__[4];
    ver[12] = __DATE__[5];
    ver[13] = 0;
    return ver;
}
