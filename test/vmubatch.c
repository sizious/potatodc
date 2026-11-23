/*
 * vmubatch.c - Executes batch test suite over VMS files headless and logs behavior.
 *
 *   vmubatch [-b bios.bin] [-s seconds] file.vms ...
 *
 * Input sequence: idle for 2 s, then presses button A for 0.2 s every 3 s,
 * cycling through D-pad directions (up/down/left/right); never triggers MODE/SLEEP.
 * Outputs one line per file (tab-separated):
 *   status  bad-call  layout  last-change(s)  distinct-frames  changing-%  blank-%  audio-%  flash-writes  name
 * status values: RUN (actively running), EXIT (triggered EXIT_EX), BADCALL (unhandled
 * BIOS entry point, HLE mode only).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/core/vmu.h"
#include "hostdci.h"

static vmue_state vmu;
static vmue_u8 bios[VMUE_ROM_SIZE];

static unsigned long hash_lcd(const vmue_u8 *p)
{
    unsigned long h = 5381;
    int i;
    for (i = 0; i < VMUE_LCD_BYTES; i++)
        h = h * 33 + p[i];
    return h;
}

/* Same test as dc/main.c (copy to VMU): vector table, else code + header. */
static int header_text(const vmue_u8 *p, int n, int min_chars)
{
    int i, chars = 0, ended = 0;
    for (i = 0; i < n; i++)
    {
        vmue_u8 c = p[i];
        if (c == 0x00) { ended = 1; continue; }
        if (ended && c != 0x20) return 0;
        if ((c >= 0x20 && c <= 0x7E) || (c >= 0xA1 && c <= 0xDF)) { if (c != 0x20) chars++; }
        else return 0;
    }
    return chars >= min_chars;
}

static int looks_like_game(const vmue_u8 *d, long n)
{
    int a, jumps = 0;
    if (n < VMUE_GAME_HEADER + VMUE_HEADER_SIZE) return 0;
    for (a = 0; a <= VEC_P3; a = a ? a + 8 : VEC_INT0)   /* each vector slot */
    {
        vmue_u8 op = d[a];
        if (op == 0x21 || op == 0x01 || op == 0x11 || op == 0xA0 || op == 0xB0 || (op >= 0x28 && op <= 0x2F))
            jumps++;
    }
    if (jumps >= 8) return 1;
    return !header_text(d, 16, 4) && header_text(d + VMUE_GAME_HEADER, 16, 1);   /* 4: not two stray bytes of code */
}

#define MAX_HASH 4096

int main(int argc, char **argv)
{
    static vmue_u8 vms[VMUE_FLASH_SIZE];
    static unsigned long seen[MAX_HASH];
    const char *bios_path = NULL;
    int seconds = 60, a = 1;

    while (a < argc && argv[a][0] == '-')
    {
        if (!strcmp(argv[a], "-b") && a + 1 < argc) bios_path = argv[a + 1], a += 2;
        else if (!strcmp(argv[a], "-s") && a + 1 < argc) seconds = atoi(argv[a + 1]), a += 2;
        else break;
    }
    if (bios_path)
    {
        FILE *f = fopen(bios_path, "rb");
        if (!f || fread(bios, 1, sizeof bios, f) != sizeof bios) { fprintf(stderr, "bad bios %s\n", bios_path); return 1; }
        fclose(f);
    }

    for (; a < argc; a++)
    {
        FILE *f = fopen(argv[a], "rb");
        long n;
        int frame, frames = seconds * 60, nseen = 0, changing = 0, blank = 0, last_change = 0;
        unsigned long prev = 0;
        unsigned long audio_nz = 0, audio_all = 0;
        vmue_u8 lcd[VMUE_LCD_BYTES];
        static vmue_s16 pcm[4096];
        const char *name = strrchr(argv[a], '/');
        name = name ? name + 1 : argv[a];

        if (!f) { printf("NOFILE\t-\t-\t-\t-\t-\t-\t-\t%s\n", name); continue; }
        n = (long)fread(vms, 1, sizeof vms, f);
        fclose(f);

        vmue_init(&vmu, bios_path ? bios : NULL);
        vmue_audio_config(&vmu, 22050, 8000);
        n = (long)host_dci_to_vms(argv[a], vms, (vmue_u32)n);
        if (vmue_load_game(&vmu, vms, (vmue_u32)n) != 0)
        {
            printf("TOOBIG\t-\t-\t-\t-\t-\t-\t-\t%s\n", name);
            continue;
        }
        vmue_set_date(&vmu, 2026, 11, 17, 12, 0, 0);

        for (frame = 0; frame < frames && vmu.status == VMUE_RUNNING; frame++)
        {
            int t = frame % 180, i;
            unsigned long h;
            vmue_u8 btn = 0;
            if (frame >= 120)
            {
                if (t < 12) btn = VMUE_BTN_A;
                else if (t >= 90 && t < 102) btn = (vmue_u8)(1 << ((frame / 180) & 3));   /* D-pad */
            }
            vmue_set_buttons(&vmu, btn);
            vmue_run(&vmu, (frame % 3 == 2) ? 547 : 546);
            vmue_get_lcd(&vmu, lcd);
            h = hash_lcd(lcd);
            if (frame > 0 && h != prev) { changing++; last_change = frame; }
            prev = h;
            for (i = 0; i < VMUE_LCD_BYTES && !lcd[i]; i++) ;
            if (i == VMUE_LCD_BYTES) blank++;
            for (i = 0; i < nseen && seen[i] != h; i++) ;
            if (i == nseen && nseen < MAX_HASH) seen[nseen++] = h;
            for (;;)
            {
                vmue_u32 k, m = vmue_audio_read(&vmu, pcm, 4096);
                if (!m) break;
                for (k = 0; k < m; k++) if (pcm[k] > 200 || pcm[k] < -200) audio_nz++;
                audio_all += m;
            }
        }
        printf("%s\t%04X\t%s\t%.1f\t%d\t%d\t%d\t%d\t%lu\t%s\n",
               vmu.status == VMUE_RUNNING ? "RUN" : vmu.status == VMUE_EXITED ? "EXIT" : "BADCALL",
               vmu.status == VMUE_BAD_BIOS_CALL ? vmu.bad_call_pc : 0,
               looks_like_game(vms, n) ? "game" : "data?",
               last_change / 60.0, nseen,
               frame ? changing * 100 / frame : 0, frame ? blank * 100 / frame : 0,
               audio_all ? (int)(audio_nz * 100 / audio_all) : 0, (unsigned long)vmu.flash_writes, name);
        fflush(stdout);
    }
    return 0;
}
