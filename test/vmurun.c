/*
 * vmurun.c - Headless PC test harness for the PotatoDC core.
 *
 *   vmurun <file.vms> [seconds] [out_prefix] [every_n_frames] [press_spec]
 *   VMU_BIOS=dump.bin vmurun BIOS ...                    (boots official BIOS on an empty VMU)
 *   VMU_BIOS=dump.bin BIOS_BOOT=1 vmurun image.vmu ...   (boots official BIOS on specified VMU image)
 *
 * Executes emulation at 60 frames per second of emulated time and generates:
 *   <out_prefix>.png  Contact sheet of LCD frames captured every N frames
 *   <out_prefix>.wav  Synthesized audio at 22,050 Hz
 *   <out_prefix>.lcd  Raw 192-byte frame dump per frame (for playback analysis)
 * press_spec: comma-delimited "frame:buttons" list (buttons from UDLRABMS), e.g.
 *   "120:A,130:,600:M" presses A at frame 120 and releases it at frame 130.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../src/core/vmu.h"
#include "hostdci.h"

static vmue_state g_vmu;

/* ---------- tiny PNG writer (stored deflate, 8-bit grey) ---------- */

static unsigned long crc_table[256];

static void crc_init(void)
{
    unsigned long c;
    int n, k;
    for (n = 0; n < 256; n++)
    {
        c = (unsigned long)n;
        for (k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320UL ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

static unsigned long crc(unsigned long c, const unsigned char *b, size_t n)
{
    size_t i;
    c ^= 0xFFFFFFFFUL;
    for (i = 0; i < n; i++)
        c = crc_table[(c ^ b[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFUL;
}

static void be32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);  p[3] = (unsigned char)v;
}

static void chunk(FILE *f, const char *type, const unsigned char *data, size_t n)
{
    unsigned char hdr[8], tail[4];
    unsigned long c;
    be32(hdr, (unsigned long)n);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, f);
    if (n) fwrite(data, 1, n, f);
    c = crc(0, hdr + 4, 4);
    c = crc(c, data, n);
    be32(tail, c);
    fwrite(tail, 1, 4, f);
}

static int write_png(const char *path, const unsigned char *grey, int w, int h)
{
    FILE *f = fopen(path, "wb");
    static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    unsigned char ihdr[13];
    size_t raw_n = (size_t)(w + 1) * h, blocks, z_n, i, pos, o;
    unsigned char *raw, *z;
    unsigned long a = 1, b = 0;

    if (!f) return -1;
    raw = (unsigned char *)malloc(raw_n);
    for (i = 0; i < (size_t)h; i++)
    {
        raw[i * (w + 1)] = 0;
        memcpy(raw + i * (w + 1) + 1, grey + i * w, (size_t)w);
    }
    blocks = (raw_n + 65534) / 65535;
    z_n = 2 + blocks * 5 + raw_n + 4;
    z = (unsigned char *)malloc(z_n);
    o = 0;
    z[o++] = 0x78; z[o++] = 0x01;
    for (pos = 0; pos < raw_n; pos += 65535)
    {
        size_t len = raw_n - pos > 65535 ? 65535 : raw_n - pos;
        z[o++] = (unsigned char)(pos + len >= raw_n ? 1 : 0);
        z[o++] = (unsigned char)len; z[o++] = (unsigned char)(len >> 8);
        z[o++] = (unsigned char)~len; z[o++] = (unsigned char)(~len >> 8);
        memcpy(z + o, raw + pos, len);
        o += len;
    }
    for (i = 0; i < raw_n; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    be32(z + o, (b << 16) | a); o += 4;

    fwrite(sig, 1, 8, f);
    be32(ihdr, (unsigned long)w); be32(ihdr + 4, (unsigned long)h);
    ihdr[8] = 8; ihdr[9] = 0; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, o);
    chunk(f, "IEND", 0, 0);
    fclose(f);
    free(raw); free(z);
    return 0;
}

/* ---------- WAV ---------- */

static void le32(unsigned char *p, unsigned long v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static void le16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }

static void write_wav(const char *path, const short *s, unsigned long n, unsigned long rate)
{
    unsigned char h[44];
    FILE *f = fopen(path, "wb");
    if (!f) return;
    memcpy(h, "RIFF", 4); le32(h + 4, 36 + n * 2); memcpy(h + 8, "WAVEfmt ", 8);
    le32(h + 16, 16); le16(h + 20, 1); le16(h + 22, 1); le32(h + 24, rate); le32(h + 28, rate * 2);
    le16(h + 32, 2); le16(h + 34, 16); memcpy(h + 36, "data", 4); le32(h + 40, n * 2);
    fwrite(h, 1, 44, f);
    fwrite(s, 2, n, f);
    fclose(f);
}

/* ---------- main ---------- */

static unsigned char parse_buttons(const char *s)
{
    unsigned char m = 0;
    for (; *s && *s != ','; s++)
    {
        switch (*s)
        {
        case 'U': m |= VMUE_BTN_UP; break;
        case 'D': m |= VMUE_BTN_DOWN; break;
        case 'L': m |= VMUE_BTN_LEFT; break;
        case 'R': m |= VMUE_BTN_RIGHT; break;
        case 'A': m |= VMUE_BTN_A; break;
        case 'B': m |= VMUE_BTN_B; break;
        case 'M': m |= VMUE_BTN_MODE; break;
        case 'S': m |= VMUE_BTN_SLEEP; break;
        default: break;
        }
    }
    return m;
}

int main(int argc, char **argv)
{
    const char *path, *prefix = "out", *press = "";
    double seconds = 10.0;
    int every = 30, frames, f, cols = 8, shots, distinct = 0;
    long size;
    unsigned char *vms, lcd[VMUE_LCD_BYTES], prev[VMUE_LCD_BYTES];
    unsigned char *sheet;
    int sw, sh, scale = 3, cell_w, cell_h, shot = 0;
    short *audio;
    unsigned long audio_n = 0, audio_cap, nonzero = 0;
    unsigned long hz_seen[4] = { 0, 0, 0, 0 };
    char name[512];
    FILE *fp, *lcdf;
    clock_t t0, t1;
    vmue_u32 frac = 0;

    if (argc < 2)
    {
        fprintf(stderr, "usage: vmurun file.vms [seconds] [out_prefix] [every_n_frames] [press_spec]\n");
        return 2;
    }
    path = argv[1];
    if (argc > 2) seconds = atof(argv[2]);
    if (argc > 3) prefix = argv[3];
    if (argc > 4) every = atoi(argv[4]);
    if (argc > 5) press = argv[5];
    if (every < 1) every = 1;

    if (!strcmp(path, "BIOS"))
    {
        vms = (unsigned char *)malloc(1);
        size = 0;
        fp = NULL;
    }
    else if (!(fp = fopen(path, "rb"))) { fprintf(stderr, "cannot open %s\n", path); return 1; }
    if (fp)
    {
    fseek(fp, 0, SEEK_END); size = ftell(fp); fseek(fp, 0, SEEK_SET);
    vms = (unsigned char *)malloc((size_t)size);
    if (fread(vms, 1, (size_t)size, fp) != (size_t)size) { fclose(fp); return 1; }
    fclose(fp);
    }

    {
        /* VMU_BIOS=path/to/dump.bin: run the program with an official BIOS */
        static vmue_u8 bios[VMUE_ROM_SIZE];
        const char *bp = getenv("VMU_BIOS");
        FILE *bf = bp ? fopen(bp, "rb") : NULL;
        int ok = bf && fread(bios, 1, sizeof bios, bf) == sizeof bios;
        if (bf) fclose(bf);
        if (bp && !ok) { fprintf(stderr, "VMU_BIOS: cannot read 64 KB from %s\n", bp); return 1; }
        vmue_init(&g_vmu, ok ? bios : 0);
        if (ok) printf("bios            : %s\n", bp);
    }
    vmue_audio_config(&g_vmu, 22050, 8000);
    if (!size || getenv("BIOS_BOOT"))
    {
        /* BIOS: an empty VMU; BIOS_BOOT=1 with a .vmu image: that image */
        if (size == VMUE_FLASH_SIZE)
            memcpy(g_vmu.flash, vms, VMUE_FLASH_SIZE);
        else
            vmue_format_flash(&g_vmu, 2026, 11, 15, 12, 0, 0);
        if (vmue_boot_bios(&g_vmu) != 0) { fprintf(stderr, "BIOS mode needs VMU_BIOS=dump.bin\n"); return 1; }
    }
    else
    {
    size = (long)host_dci_to_vms(argv[1], vms, (vmue_u32)size);
    if (vmue_load_game(&g_vmu, vms, (vmue_u32)size) != 0) { fprintf(stderr, "file too big\n"); return 1; }
    vmue_set_date(&g_vmu, 2026, 11, 15, 12, 0, 0);
    }

    frames = (int)(seconds * 60.0);
    shots = (frames + every - 1) / every;
    cell_w = VMUE_LCD_W * scale + 4;
    cell_h = VMUE_LCD_H * scale + 4;
    sw = cols * cell_w;
    sh = ((shots + cols - 1) / cols) * cell_h;
    sheet = (unsigned char *)malloc((size_t)sw * sh);
    memset(sheet, 40, (size_t)sw * sh);
    audio_cap = (unsigned long)(seconds * 22050.0) + 4096;
    audio = (short *)malloc(audio_cap * sizeof(short));
    memset(prev, 0xAA, sizeof prev);

    sprintf(name, "%s.lcd", prefix);
    lcdf = fopen(name, "wb");

    crc_init();
    t0 = clock();
    for (f = 0; f < frames; f++)
    {
        const char *p = press;
        vmue_u32 ticks;
        /* apply scheduled button changes */
        while (*p)
        {
            int at = atoi(p);
            const char *colon = strchr(p, ':');
            if (!colon) break;
            if (at == f) vmue_set_buttons(&g_vmu, parse_buttons(colon + 1));
            p = strchr(colon, ',');
            if (!p) break;
            p++;
        }

        /* 32768 / 60 = 546.133... */
        frac += 32768;
        ticks = frac / 60;
        frac -= ticks * 60;
        vmue_run(&g_vmu, ticks);

        {
            vmue_u32 hz = vmue_cpu_hz(&g_vmu);
            hz_seen[hz < 10000 ? 0 : hz < 100000 ? 1 : hz < 500000 ? 2 : 3]++;
        }

        if (audio_n < audio_cap)
            audio_n += vmue_audio_read(&g_vmu, audio + audio_n, audio_cap - audio_n);

        vmue_get_lcd(&g_vmu, lcd);
        if (lcdf) fwrite(lcd, 1, sizeof lcd, lcdf);
        if (memcmp(lcd, prev, sizeof lcd) != 0) { distinct++; memcpy(prev, lcd, sizeof lcd); }

        if (f % every == 0)
        {
            int x, y, ox = (shot % cols) * cell_w + 2, oy = (shot / cols) * cell_h + 2;
            for (y = 0; y < VMUE_LCD_H * scale; y++)
                for (x = 0; x < VMUE_LCD_W * scale; x++)
                {
                    int px = x / scale, py = y / scale;
                    int on = (lcd[py * 6 + px / 8] >> (7 - (px & 7))) & 1;
                    sheet[(size_t)(oy + y) * sw + ox + x] = (unsigned char)(on ? 20 : 200);
                }
            shot++;
        }
        if (g_vmu.status != VMUE_RUNNING)
        {
            printf("stopped at frame %d: status %d (pc %04X)\n", f, g_vmu.status, g_vmu.bad_call_pc);
            break;
        }
    }
    t1 = clock();
    if (lcdf) fclose(lcdf);

    {
        unsigned long k;
        for (k = 0; k < audio_n; k++) if (audio[k] != 0) nonzero++;
    }

    sprintf(name, "%s.png", prefix);
    write_png(name, sheet, sw, sh);
    sprintf(name, "%s.wav", prefix);
    write_wav(name, audio, audio_n, 22050);

    printf("frames run      : %d (%.1f s emulated, %.3f s host)\n", f, f / 60.0, (double)(t1 - t0) / CLOCKS_PER_SEC);
    printf("distinct frames : %d\n", distinct);
    printf("final pc        : %04X bank %d  status %d\n", g_vmu.pc, g_vmu.bank, g_vmu.status);
    printf("cpu clock frames: quartz %lu, RC/12 %lu, RC/6 %lu, CF %lu\n", hz_seen[0], hz_seen[1], hz_seen[2], hz_seen[3]);
    printf("audio samples   : %lu (%lu non-zero)\n", audio_n, nonzero);
    printf("clock           : %02d:%02d:%02d\n", g_vmu.ram[0][V_HOUR], g_vmu.ram[0][V_MINUTE], g_vmu.ram[0][V_SECOND]);
    return 0;
}
