/*
 * main.c - PotatoDC - VMU Emulator, a DreamPotato rewrite for the Sega
 * Dreamcast (KallistiOS). Core: ../core (C port of DreamPotato, MIT).
 *
 * Two modes, chosen at start-up:
 *
 *   standalone  one program, started at once, no file browser: the one in
 *               the romdisk (make VMS=...), or a file on the disc (a Ginsu
 *               argument, make PROGRAM=..., or named like the binary; see
 *               find_external).
 *   normal      a file browser over /cd, /pc (dcload), /sd and /ide;
 *               Y = Run BIOS when a Sega BIOS is chosen.
 *
 * START opens the menu in both (Copy to VMU, Sound, TV filter, VMU, BIOS,
 * Reset, About, Exit...). Leaving PotatoDC starts GinBoot when the build
 * embeds it (make GINBOOT=...), else returns to dcload if attached, else to
 * the BIOS menu (platform.c).
 *
 * Playing: D-pad = VMU D-pad, A = A, B = B, X = SLEEP, Y = MODE.
 *
 * The VMU screen is drawn large on the TV with a little LCD persistence (VMU
 * demos flicker pixels to fake grey shades) and is mirrored to the real VMUs
 * in the controllers' first slots (A1-D1).
 */
#include <kos.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <dc/sound/stream.h>
#include <dc/maple/vmu.h>
#include <dc/vmufs.h>
#ifdef DEBUG
#include <arch/gdb.h>
#endif

#include "../core/vmu.h"
#include "platform.h"
#include "theme.h"
#include "save.h"
#include "version.h"

KOS_INIT_FLAGS(INIT_DEFAULT);

/* KOS' AICA (ARM) sound driver image, from libkallisti */
extern const unsigned char snd_stream_drv_data[];
extern const int snd_stream_drv_size;

/*
 * Since KOS commit 8690c6dd (June 2026) the ARM driver unmasks its timer FIQ
 * with "msr CPSR_c, r0", which Flycast and Demul ignore: the driver never
 * ticks and every stream stays silent. "msr CPSR_fc, r0" does the same on a
 * real ARM7 (r0 holds the current CPSR with only I/F changed) and works in
 * emulators. Same fix as the Hitmen player.
 */
#define ARM_MSR_CPSR_C_R0   0xE121F000u     /* msr CPSR_c, r0  (control field only) */
#define ARM_MSR_CPSR_FC_R0  0xE129F000u     /* msr CPSR_fc, r0 (flags and control) */

static void fix_sound_driver(void)
{
    uint32_t *p = (uint32_t *)snd_stream_drv_data;
    int i;
    for (i = 0; i < snd_stream_drv_size / 4; i++)
        if (p[i] == ARM_MSR_CPSR_C_R0)
        {
            p[i] = ARM_MSR_CPSR_FC_R0;
            dcache_wback_range((uintptr_t)&p[i], 4);
            return;
        }
}

/* ---------------------------------------------------------------------- */

#define AUDIO_RATE      22050
#define AUDIO_BUF_BYTES 8192

#define TXT_W           512
#define TXT_H           512
#define TXT_Y           48     /* text starts 10% down: TVs crop the overscan edges */
#define TXT_ROWS        16     /* rows 0-15 end at y=432 (title-safe bottom) */

#define LCD_SCALE       8      /* 384x256: leaves room for text inside the TV safe area */
#define LCD_X           ((SCREEN_W - VMUE_LCD_W * LCD_SCALE) / 2)
#define LCD_Y           72


#define PERSIST         96      /* 0..255: how much of the previous frame stays */
#define LCD_TEX_W       64      /* the emulated screen's texture (48x32 used) */
#define LCD_TEX_H       32
#define LCD_ROW_BYTES   (VMUE_LCD_W / 8)
#define VMU_SEND_MS     50      /* the real VMUs' screens: at most ~20 updates/s */
#define PROG_UPDATE_MS  33      /* the copy progress bar: at most ~30 updates/s */
#define BEEP_WAIT_MS    500     /* Exit: how long the last beep may still play */
#define STICK_DEADZONE  64      /* analog stick, -128..127: past this it is the D-pad */
#define US_PER_S        1000000
#define STALL_MAX_US    100000  /* after a stall, don't race to catch up */

#define MAX_ENTRIES     256
#define LIST_ROW        3       /* browser list: rows 3..12 */
static int g_list_rows = 10;     /* list rows on screen (THEME.INI [list] rows) */
#define LIST_ROWS       g_list_rows

typedef struct
{
    char path[256];
    char name[64];
    char desc[64];                  /* VMS description (32), or the file name */
} vms_file;

typedef struct
{
    char    name[64];
    uint8_t dir;
} dir_entry;

static vmue_state  g_vmu;
static vms_file   g_cur;             /* the program being played (or copied) */
static int        g_bios_mode;       /* menu Run BIOS: the Sega BIOS runs on an empty VMU */
static char       g_bios_image[256]; /* ... or on this .VMU image ("" = empty VMU) */
static int        can_run_bios(void);
static int        g_playing;         /* 1 while a program runs */
static int        g_menu;            /* START menu: 0 none, 1 menu, 2 credits */
static int        g_standalone;      /* the romdisk had a .VMS */

static dir_entry *g_ent;             /* normal mode: current directory */
static int        g_nent;
static char       g_cwd[256];        /* "" = the list of devices */
static int        g_sel, g_top;
static vms_file   g_selinfo;         /* description of the selected .VMS */
static int        g_selinfo_idx = -1;

static pvr_ptr_t  g_lcd_tex;
static pvr_ptr_t  g_txt_tex;
static uint16_t   g_lcd_pix[LCD_TEX_W * LCD_TEX_H] __attribute__((aligned(CACHE_LINE)));
static uint16_t  *g_txt_pix;
static uint8_t    g_level[VMUE_LCD_W * VMUE_LCD_H];   /* 0 = off, 255 = on */
static uint8_t    g_lcd_bits[VMUE_LCD_BYTES];
static uint8_t    g_sent_bits[4][VMUE_LCD_BYTES];   /* last picture sent to A1..D1 */
static uint8_t    g_sent_ok[4];                     /* g_sent_bits[port] is on that VMU */
static uint64_t   g_last_vmu_send;

static snd_stream_hnd_t g_stream = SND_STREAM_INVALID;
static volatile int g_muted;        /* menu: Sound */
static int16_t    g_abuf[AUDIO_BUF_BYTES / 2] __attribute__((aligned(CACHE_LINE)));

/* end-of-copy beep, mixed in by audio_cb() */
#define BEEP_MAX (AUDIO_RATE / 2)
static int16_t      g_beep[BEEP_MAX];
static volatile int g_beep_len, g_beep_pos;

static uint8_t   *g_vms_data;

/* Official VMU BIOS dumps (64 KB) found as VMU_BIOS.BIN, one per device;
   the menu picks one, or the built-in stand-ins (HLE) */
#define BIOS_NAME   "VMU_BIOS.BIN"
#define BIOS_SIZE   VMUE_ROM_SIZE
#define ROM_ERASED  0xFF            /* an unprogrammed byte */
#define LOAD_FILE_MAX  (2 * VMUE_FLASH_SIZE)   /* the largest file read (a whole .VMU is 128 KB) */
#define VMS_DESC       0x10    /* VMS header: the long description (shown in the file list) */
/* VMI file (the VMS's companion: its description and VMU file entry) */
#define VMI_DESC       0x04    /* VMUE_DESC_LEN characters: the description */
#define VMI_FILENAME   0x58    /* VMU_FILENAME_SIZE characters: the VMU file name */
#define VMI_MODE       0x64    /* 16 bits: VMI_MODE_* */
#define VMI_SIZE       0x6C    /* a complete VMI */
#define VMI_MODE_NOCOPY  0x01  /* copy protected */
#define VMI_MODE_GAME    0x02  /* a game (else a data file) */
#define BIOS_MAX    10
#define BIOS_VER_LEN   40      /* "v1.005 (1999/10/26)", with room to spare */
static struct { uint8_t *data; char from[64]; char ver[BIOS_VER_LEN]; } g_bioses[BIOS_MAX];
static int        g_nbios;
static int        g_bios_sel;        /* 0 = built-in/HLE, i = g_bioses[i - 1]; for the next start */
static int        g_bios_auto;       /* the default: 0 = built-in/HLE, else the embedded dump */
static int        g_bios_run;        /* the one the program runs with */

/* A kept BIOS's file name ("vmu_bios.bin"), without its folder */
static const char *bios_file(int k)
{
    const char *s = strrchr(g_bioses[k].from, '/');
    return s ? s + 1 : g_bioses[k].from;
}

/* "BIOS: Sega v1.005 (1999/10/26)" (its own version string), "BIOS: Sega
   vmu_bios.bin" when it has none, or "BIOS: Built-in/HLE" */
static const char *bios_name(int sel)
{
    static char s[56];
    if (sel < 1 || sel > g_nbios)
        return "BIOS: Built-in/HLE";
    /* "Sega": an official dump, as opposed to the built-in stand-ins */
    if (g_bioses[sel - 1].ver[0])
        snprintf(s, sizeof s, "BIOS: Sega %s", g_bioses[sel - 1].ver);
    else
        snprintf(s, sizeof s, "BIOS: Sega %s", bios_file(sel - 1));
    return s;
}

/* ---------------------------------------------------------------------- */
/* Files                                                                  */
/* ---------------------------------------------------------------------- */

static int ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), m = strlen(ext), i;
    if (n <= m)
        return 0;
    for (i = 0; i < m; i++)
        if (toupper((unsigned char)s[n - m + i]) != toupper((unsigned char)ext[i]))
            return 0;
    return 1;
}

/* Programs PotatoDC lists and plays: .VMS, .DCI (Nexus card dumps) and
   .VMU (a whole VMU's flash: its game is played) */
static int is_program_file(const char *s)
{
    return ends_with(s, ".vms") || ends_with(s, ".dci") || ends_with(s, ".vmu");
}

/* A container (.DCI, .VMU) that carries its own directory entry */
static int has_dirent(const char *s)
{
    return ends_with(s, ".dci") || ends_with(s, ".vmu");
}

static long load_file(const char *path, uint8_t **out)
{
    FILE *f = fopen(path, "rb");
    long n;
    *out = NULL;
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > LOAD_FILE_MAX)      /* refuse anything huge */
    {
        fclose(f);
        return -1;
    }
    *out = (uint8_t *)malloc((size_t)n + 1);
    if (!*out || fread(*out, 1, (size_t)n, f) != (size_t)n)
    {
        fclose(f);
        free(*out);
        *out = NULL;
        return -1;
    }
    fclose(f);
    return n;
}

/*
 * Load a program as VMS bytes: a .VMS as it is, a .DCI decoded (its 32-byte
 * directory entry goes to *info). info->type is 0 for a plain VMS.
 */
static long load_program(const char *path, uint8_t **out, vmue_dci_info *info)
{
    uint8_t *raw, *vms;
    long n = load_file(path, &raw);
    vmue_u32 size;

    if (info)
        memset(info, 0, sizeof *info);
    *out = raw;
    if (n < 0 || !has_dirent(path))
        return n;
    *out = NULL;
    vms = (uint8_t *)malloc((size_t)n);
    if (ends_with(path, ".vmu"))
    {
        int rv = vms ? vmue_vmu_extract_game(raw, (vmue_u32)n, vms, (vmue_u32)n, &size, info) : -1;
        if (rv != 0)
        {
            printf("%s: %s\n", path, rv == -2 ? "this VMU holds no game" : "not a 128 KB VMU image");
            free(vms);
            free(raw);
            return -1;
        }
    }
    else if (!vms || vmue_dci_decode(raw, (vmue_u32)n, vms, (vmue_u32)n, &size, info) != 0)
    {
        printf("%s: not a DCI file\n", path);
        free(vms);
        free(raw);
        return -1;
    }
    free(raw);
    *out = vms;
    return (long)size;
}

/* The VMI next to a VMS: same name, last letter I (same case). */
static void vmi_path_of(const char *vms, char *out, size_t size)
{
    size_t len;
    snprintf(out, size, "%s", vms);
    len = strlen(out);
    if (len)
        out[len - 1] = (out[len - 1] == 's') ? 'i' : 'I';
}

/* Description from the VMI (VMI_DESC); for a DCI, the VMS header's
   Dreamcast description (header + VMS_DESC); else the name. */
static void read_description(vms_file *vf)
{
    char vmi[256];
    uint8_t *data;
    long n;
    int i;

    if (has_dirent(vf->path))
    {
        vmue_dci_info info;
        n = load_program(vf->path, &data, &info);
        if (n >= (long)info.header_block * VMUE_BLOCK_SIZE + VMS_DESC + VMUE_DESC_LEN)
            memcpy(vf->desc, data + info.header_block * VMUE_BLOCK_SIZE + VMS_DESC, VMUE_DESC_LEN);
        n = VMI_DESC + VMUE_DESC_LEN;        /* desc is filled: clean it below */
    }
    else
    {
        vmi_path_of(vf->path, vmi, sizeof vmi);
        n = load_file(vmi, &data);
        if (n >= VMI_DESC + VMUE_DESC_LEN)
            memcpy(vf->desc, data + VMI_DESC, VMUE_DESC_LEN);
    }
    if (n >= VMI_DESC + VMUE_DESC_LEN)
    {
        vf->desc[VMUE_DESC_LEN] = 0;
        for (i = 0; i < VMUE_DESC_LEN; i++)
            if (vf->desc[i] && (vf->desc[i] < 32 || vf->desc[i] > 126))
                vf->desc[i] = ' ';
        for (i = VMUE_DESC_LEN - 1; i >= 0 && (vf->desc[i] == ' ' || vf->desc[i] == 0); i--)
            vf->desc[i] = 0;
    }
    free(data);
    if (!vf->desc[0])
        snprintf(vf->desc, sizeof vf->desc, "%s", vf->name);
}

static void make_file(vms_file *vf, const char *dir, const char *name)
{
    size_t ld = strlen(dir), ln = strlen(name);
    memset(vf, 0, sizeof *vf);
    snprintf(vf->name, sizeof vf->name, "%s", name);
    if (ld + 1 + ln < sizeof vf->path)      /* a cut path would name another file */
    {
        memcpy(vf->path, dir, ld);
        vf->path[ld] = '/';
        memcpy(vf->path + ld + 1, name, ln + 1);
    }
    else
        printf("file: path too long: %s/%s\n", dir, name);   /* path stays "": it fails to open */
    read_description(vf);
}

/*
 * Look for official BIOS dumps named VMU_BIOS.BIN, at the root and in a
 * BIOS folder of: the romdisk (make BIOS=... puts it at its root), then, in
 * normal mode, the disc, SD card, IDE and dcload. Each one accepted (exactly
 * 64 KB, its firmware table there: $0100 FM_WRT_EX and $01F0 EXIT_EX not
 * empty) is kept; the menu picks one of them or the built-in stand-ins
 * (core/vmu_hle.c). The first one found is used by default.
 */
/* "v1.005 (1999/10/26)" from the BIOS's own
   "Version 1.005,1999/10/26,315-6208-05,..." string (US and Japanese dumps
   have it), or "" */
static void bios_version(const uint8_t *rom, char *out, size_t size)
{
    long i;
    out[0] = 0;
    for (i = 0; i + 8 < BIOS_SIZE; i++)
        if (!memcmp(rom + i, "Version ", 8))
        {
            const char *v = (const char *)rom + i + 8, *c1, *c2;
            c1 = memchr(v, ',', 16);
            c2 = c1 ? memchr(c1 + 1, ',', 16) : NULL;
            if (c1 && c2)                   /* the part number after it is left out */
                snprintf(out, size, "v%.*s (%.*s)", (int)(c1 - v), v, (int)(c2 - c1 - 1), c1 + 1);
            else if (c1)
                snprintf(out, size, "v%.*s", (int)(c1 - v), v);
            return;
        }
}

/* Keep path if it is a VMU BIOS dump (64 KB, firmware table there) not
   already kept; quiet = no message for a file that is not one */
static void add_bios(const char *path, int quiet)
{
    uint8_t *data;
    long size = load_file(path, &data);
    int k;
    if (size < 0 || g_nbios >= BIOS_MAX)
    {
        free(size < 0 ? NULL : data);
        return;
    }
    if (size != BIOS_SIZE || data[VMUE_BIOS_FM_WRT_EX] == ROM_ERASED || data[VMUE_BIOS_EXIT_EX] == ROM_ERASED)   /* its service table is there */
    {
        if (!quiet)
            printf("bios: %s ignored (%ld bytes, not a VMU BIOS)\n", path, size);
        free(data);
        return;
    }
    for (k = 0; k < g_nbios; k++)
        if (!memcmp(g_bioses[k].data, data, BIOS_SIZE))
        {
            printf("bios: %s is the same as %s\n", path, g_bioses[k].from);
            free(data);
            return;
        }
    g_bioses[g_nbios].data = data;
    snprintf(g_bioses[g_nbios].from, sizeof g_bioses[g_nbios].from, "%s", path);
    bios_version(data, g_bioses[g_nbios].ver, sizeof g_bioses[g_nbios].ver);
    printf("bios: %s %s\n", path, g_bioses[g_nbios].ver);
    g_nbios++;
}

static void load_bios(int all_devices)
{
    static const char *devs[] = { "/rd", "/cd", "/sd", "/ide", "/pc" };
    int i, n = all_devices ? (int)(sizeof devs / sizeof devs[0]) : 1;

    for (i = 0; i < n && g_nbios < BIOS_MAX; i++)
    {
        char path[300], dir[32];
        DIR *d;
        struct dirent *de;
        if (!strcmp(devs[i], "/pc") && !storage_has_dcload())
            continue;
        /* VMU_BIOS.BIN at the root, then every .BIN of a BIOS folder */
        snprintf(path, sizeof path, "%s/%s", devs[i], BIOS_NAME);
        add_bios(path, 0);
        snprintf(dir, sizeof dir, "%s/BIOS", devs[i]);
        d = opendir(dir);
        if (!d)
            continue;
        while ((de = readdir(d)) != NULL && g_nbios < BIOS_MAX)
            if (ends_with(de->d_name, ".bin"))
            {
                snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
                add_bios(path, 1);
            }
        closedir(d);
    }
    if (!g_nbios)
        printf("bios: none found, using the built-in stand-ins\n");
    else
    {
        /* The built-in/HLE BIOS by default (the most compatible); a dump
           embedded at build time (make BIOS=, in /rd) was chosen on purpose,
           so it is the default then. The others are offered in the menu. */
        int k;
        g_bios_auto = 0;
        for (k = 0; k < g_nbios && !g_bios_auto; k++)
            if (!strncmp(g_bioses[k].from, "/rd/", 4))
                g_bios_auto = k + 1;
        g_bios_sel = g_bios_auto;
        if (g_bios_auto)
            printf("bios: using the embedded %s\n", g_bioses[g_bios_auto - 1].ver);
        else
            printf("bios: using the built-in/HLE one (dumps offered in the menu)\n");
    }
}

/*
 * Standalone from the disc, the program being a file there (not built in):
 *   1. named on the Ginsu command line: Ginsu.Command = \VMU\POTATODC.BIN NOICE.VMS
 *      (a relative name is in Ginsu.Path, the base path; \... is from the disc root),
 *      so one POTATODC.BIN serves every program;
 *   2. named at build time: make PROGRAM=/VMU/NOICE.VMS (a path on the disc);
 *   3. named like the binary, when a Ginsu menu started it: \VMU\NOICE.BIN
 *      plays NOICE.VMS next to it.
 * Without an extension, NAME.VMS (with NAME.VMI for the description), else
 * NAME.DCI, else NAME.VMU is taken.
 */

/* path = "/cd/DIR/NAME.EXT", or "/cd/DIR/NAME" to try the extensions */
static int find_program_file(vms_file *vf, const char *path, const char *why)
{
    static const char *const ext[] = { "", ".VMS", ".DCI", ".VMU", ".vms", ".dci", ".vmu" };
    char dir[256], base[64];
    const char *slash = strrchr(path, '/');
    unsigned i, first;

    if (!slash || slash == path || (size_t)(slash - path) >= sizeof dir || strlen(slash + 1) >= sizeof base - 4)
    {
        printf("standalone: bad program path \"%s\" (%s)\n", path, why);
        return 0;
    }
    memcpy(dir, path, (size_t)(slash - path));
    dir[slash - path] = 0;
    snprintf(base, sizeof base, "%s", slash + 1);
    first = strchr(base, '.') ? 0 : 1;      /* a name with its extension: as it is */
    for (i = first; i < (first ? sizeof ext / sizeof ext[0] : 1); i++)
    {
        char name[64], full[320];
        FILE *f;
        snprintf(name, sizeof name, "%.59s%s", base, ext[i]);
        snprintf(full, sizeof full, "%s/%s", dir, name);
        f = fopen(full, "rb");
        if (!f)
            continue;
        fclose(f);
        make_file(vf, dir, name);
        printf("standalone: %s (%s)\n", vf->path, why);
        return 1;
    }
    printf("standalone: no %s%s in %s (%s)\n", base, first ? ".VMS / .DCI / .VMU" : "", dir, why);
    return 0;
}

/* A program path as written ("NOICE.VMS", "\VMU\NOICE", "/cd/VMU/NOICE.VMS")
   -> "/cd/..." ; a relative one is in `dir` */
static void program_path(char *out, size_t size, const char *arg, const char *dir)
{
    char p[256];
    size_t i;
    for (i = 0; i < sizeof p - 1 && arg[i]; i++)
        p[i] = arg[i] == '\\' ? '/' : arg[i];
    p[i] = 0;
    if (!strncmp(p, "/cd/", 4))
        snprintf(out, size, "%s", p);
    else if (p[0] == '/')
        snprintf(out, size, "/cd%.250s", p);
    else
        snprintf(out, size, "%.120s/%.120s", dir, p);
}

static int find_external(vms_file *vf)
{
    char self[256], dir[256], arg[256], path[256];
    char *slash, *dot;
    int ginsu = ginsu_self_path(self, sizeof self);

    if (ginsu)
    {
        slash = strrchr(self, '/');
        if (!slash)
            return 0;
        *slash = 0;                         /* self = the binary's folder */
        if (ginsu_arg(1, arg, sizeof arg))  /* 1. Ginsu.Command = \VMU\POTATODC.BIN NOICE.VMS */
        {
            if (!ginsu_base_path(dir, sizeof dir))
                snprintf(dir, sizeof dir, "%s", self);
            program_path(path, sizeof path, arg, dir);
            return find_program_file(vf, path, "on the Ginsu command line");
        }
    }
#ifdef PROGRAM_PATH
    program_path(path, sizeof path, PROGRAM_PATH, "/cd");     /* 2. make PROGRAM= */
    if (find_program_file(vf, path, "make PROGRAM="))
        return 1;
#endif
    if (!ginsu)
        return 0;
    dot = strrchr(slash + 1, '.');          /* 3. NOICE.BIN -> NOICE.VMS next to it */
    if (dot)
        *dot = 0;
    snprintf(path, sizeof path, "%.190s/%.60s", self, slash + 1);
    return find_program_file(vf, path, "named like the binary");
}

/* Standalone mode: the first program in the romdisk (make VMS=...) */
static int find_embedded(vms_file *vf)
{
    DIR *d = opendir("/rd");
    struct dirent *e;
    int found = 0;
    if (!d) return 0;
    while (!found && (e = readdir(d)) != NULL)
        if (is_program_file(e->d_name) && strlen(e->d_name) < sizeof vf->name)
        {
            make_file(vf, "/rd", e->d_name);
            found = 1;
        }
    closedir(d);
    return found;
}

/* ---------------------------------------------------------------------- */
/* Browser (normal mode)                                                  */
/* ---------------------------------------------------------------------- */

static int entry_cmp(const void *a, const void *b)
{
    const dir_entry *x = (const dir_entry *)a, *y = (const dir_entry *)b;
    if (!strcmp(x->name, "..")) return -1;
    if (!strcmp(y->name, "..")) return 1;
    if (x->dir != y->dir) return y->dir - x->dir;      /* directories first */
    return strcasecmp(x->name, y->name);
}

static void add_entry(const char *name, int dir)
{
    if (g_nent >= MAX_ENTRIES || strlen(name) >= sizeof g_ent[0].name)
        return;
    strcpy(g_ent[g_nent].name, name);
    g_ent[g_nent].dir = (uint8_t)dir;
    g_nent++;
}

/* Fill the list for g_cwd ("" = devices). Returns -1 if it cannot be read. */
static int read_dir(void)
{
    static const char *devices[] = { "cd", "pc", "sd", "ide" };
    DIR *d;
    struct dirent *e;
    unsigned i;

    if (!g_ent)
        g_ent = (dir_entry *)malloc(sizeof(dir_entry) * MAX_ENTRIES);
    g_nent = 0;
    g_sel = g_top = 0;
    g_selinfo_idx = -1;

    if (!g_cwd[0])
    {
        for (i = 0; i < sizeof devices / sizeof devices[0]; i++)
        {
            char p[8];
            if (!strcmp(devices[i], "pc") && !storage_has_dcload())
                continue;
            snprintf(p, sizeof p, "/%s", devices[i]);
            d = opendir(p);
            if (d)
            {
                closedir(d);
                add_entry(p, 1);
            }
        }
        return 0;
    }

    d = opendir(g_cwd);
    if (!d)
        return -1;
    add_entry("..", 1);
    while ((e = readdir(d)) != NULL)
    {
        int dir = (e->d_type & 4) != 0;          /* DT_DIR, as in snes4all */
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (dir || is_program_file(e->d_name))
            add_entry(e->d_name, dir);
    }
    closedir(d);
    qsort(g_ent, (size_t)g_nent, sizeof g_ent[0], entry_cmp);
    return 0;
}

static void go_up(void)
{
    char *s = strrchr(g_cwd, '/');
    char was[64] = "";
    int i;
    if (s && s != g_cwd)
    {
        snprintf(was, sizeof was, "%s", s + 1);
        *s = 0;
    }
    else
    {
        snprintf(was, sizeof was, "%.63s", g_cwd);  /* "/cd" -> device list */
        g_cwd[0] = 0;
    }
    read_dir();
    for (i = 0; i < g_nent; i++)                 /* keep the cursor on where we were */
        if (!strcmp(g_ent[i].name, was))
        {
            g_sel = i;
            g_top = i >= LIST_ROWS ? i - LIST_ROWS + 1 : 0;
            break;
        }
}

/* A on an entry: open a directory, or fill g_cur for a .VMS (returns 1). */
/* A device just opened (g_cwd = "/cd"): go on into its ROMS folder (any
   case) when it has one, so the programs show at once; B goes back up. */
static void enter_roms_folder(void)
{
    DIR *d = opendir(g_cwd);
    struct dirent *de;
    char name[64] = "";
    if (!d)
        return;
    while ((de = readdir(d)) != NULL)
        if (!strcasecmp(de->d_name, "roms"))
        {
            snprintf(name, sizeof name, "%s", de->d_name);
            break;
        }
    closedir(d);
    if (name[0] && strlen(g_cwd) + strlen(name) + 2 < sizeof g_cwd)
    {
        char dev[256];
        DIR *r;
        snprintf(dev, sizeof dev, "%s", g_cwd);
        strcat(strcat(g_cwd, "/"), name);
        r = opendir(g_cwd);                 /* a folder, not a file named ROMS */
        if (r)
            closedir(r);
        else
            snprintf(g_cwd, sizeof g_cwd, "%s", dev);
    }
}

static int open_entry(int idx)
{
    dir_entry *e = &g_ent[idx];
    if (!strcmp(e->name, ".."))
    {
        go_up();
        return 0;
    }
    if (e->dir)
    {
        char old[256];
        strcpy(old, g_cwd);
        if (!g_cwd[0])
            snprintf(g_cwd, sizeof g_cwd, "%s", e->name);
        else if (strlen(g_cwd) + strlen(e->name) + 2 < sizeof g_cwd)
            strcat(strcat(g_cwd, "/"), e->name);
        if (!old[0])
            enter_roms_folder();            /* /cd -> /cd/roms when there is one */
        if (read_dir() < 0)
        {
            strcpy(g_cwd, old);
            read_dir();
        }
        return 0;
    }
    make_file(&g_cur, g_cwd, e->name);
    return 1;
}

/* Description of the selected file, read once per selection. */
static const vms_file *selected_file(void)
{
    if (g_nent == 0 || g_ent[g_sel].dir || !g_cwd[0])
        return NULL;
    if (g_selinfo_idx != g_sel)
    {
        make_file(&g_selinfo, g_cwd, g_ent[g_sel].name);
        g_selinfo_idx = g_sel;
    }
    return &g_selinfo;
}

/* ---------------------------------------------------------------------- */
/* Text: FONT.PVR from the romdisk, else the BIOS font into a texture      */
/* ---------------------------------------------------------------------- */
/*
 * Two layouts:
 *   classic  rows 24 px apart from y=48 (BIOS font, or FONT.PVR at 13 px);
 *   panels   MAIN.PVR + FONT.PVR: text where THEME.INI says; by default the
 *            Manifest menu's 16 px grid (40x30) and its zones: A = path
 *            (row 4), B = list (rows 6-15, with a highlight bar), C =
 *            description (rows 19-24, 28 columns), D = right panel (col 31,
 *            rows 19-24), help line on row 28.
 */

#define FONT_SIZE  13           /* classic layout with FONT.PVR: 40 columns = 520 px */
#define FONT_X     60           /* centred, inside the title-safe area */
#define MAX_ITEMS  96
#define LINE_BUF   64                 /* a text line, with its name marks */
#define COLS_MAX   51                 /* the widest text box, in characters (fits LINE_BUF) */

typedef struct
{
    int16_t  x, y;
    uint8_t  size;
    int8_t   icon;                    /* ICON_*, or -1 for text */
    uint32_t argb;
    char     s[LINE_BUF];
} txt_item;

static txt_item   g_items[MAX_ITEMS];
static int        g_nitems;
static int        g_panels;          /* theme layout (MAIN + FONT): THEME.INI positions */
static int        g_bar_y = -1;      /* highlight bar behind the selected row */
/* Confirmation popup (menu items that lose the running state): its box,
   drawn behind the text when w > 0 (see draw_text_layer) */
static int        g_popup_x, g_popup_y, g_popup_w, g_popup_h;
/* Colours, RGB565: plain layout text, and the screen's texture */
#define RGB565(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define RGB565_ARGB(c)  (ARGB_OPAQUE | (((uint32_t)(c) & 0xF800) << 8) | (((uint32_t)(c) & 0x07E0) << 5) \
                        | (((uint32_t)(c) & 0x001F) << 3))
#define BLACK   RGB565(0, 0, 0)
#define WHITE   RGB565(255, 255, 255)
#define GREY    RGB565(120, 120, 120)
#define LIGHT   RGB565(200, 200, 200)
#define YELLOW  RGB565(255, 230, 120)
#define RED     RGB565(255, 120, 120)
#define GREEN   RGB565(0, 255, 0)          /* copy: done */
#define ORANGE  RGB565(255, 64, 0)         /* copy: failed */
#define VERSION_GREY RGB565(150, 150, 150) /* plain splash: the version */
/* ... and ARGB for the PowerVR */
#define PLAIN_BG_ARGB  0xFF101418u       /* background without a theme image */

/* A short notice ("Settings saved to VMU A1"), shown for NOTICE_MS over
   any screen, in the popup's colours; its box like the popup's */
#define NOTICE_MS 3000
static char       g_notice[64];
static uint64_t   g_notice_until;    /* ms */
static int        g_notice_x, g_notice_y, g_notice_w, g_notice_h;

/* VMU screen on the TV: big in the classic layout, where THEME.INI says in
   the theme layout (apply_layout) */
static float      g_lcd_scale = 8;
static int        g_lcd_x = (SCREEN_W - VMUE_LCD_W * 8) / 2, g_lcd_y = 72, g_bezel = 16;
static uint32_t   g_bezel_argb = THEME_BEZEL_DEFAULT;
#undef  LCD_SCALE
#undef  LCD_X
#undef  LCD_Y
#define LCD_SCALE g_lcd_scale
#define LCD_X     g_lcd_x
#define LCD_Y     g_lcd_y

static void txt_clear(void)
{
    g_nitems = 0;
    g_bar_y = -1;
    g_popup_w = 0;
    g_notice_w = 0;
    if (!theme_has_font())
        memset(g_txt_pix, 0, TXT_W * TXT_H * 2);
}

/*
 * A name (program, file) in a text is put between two NAME_MARK characters
 * ("Copy \001Snaky\001 to ..."): the theme layout draws it in the [colors]
 * name colour, the plain layout just leaves the marks out. Marks take no
 * room: wrap() and txt_box() only count the characters shown.
 */
#define NAME_MARK '\001'

/* "File:", "Device", "Folder" ... ([colors] entry, else dim) */
#define ENTRY_COLOR (g_theme.entry ? g_theme.entry : g_theme.dim)

static void strip_marks(char *dst, size_t size, const char *s)
{
    size_t o = 0;
    for (; *s && o + 1 < size; s++)
        if (*s != NAME_MARK)
            dst[o++] = *s;
    dst[o] = 0;
}

/* String at pixel (x, y), size px per character (FONT.PVR); fg is RGB565. */
static void txt_at(int x, int y, int size, uint32_t fg, const char *s0)
{
    txt_item *it;
    char s[LINE_BUF];
    strip_marks(s, sizeof s, s0);
    if (g_nitems >= MAX_ITEMS || !s[0])
        return;
    it = &g_items[g_nitems++];
    it->x = (int16_t)x;
    it->y = (int16_t)y;
    it->size = (uint8_t)size;
    it->icon = -1;
    it->argb = RGB565_ARGB(fg);
    snprintf(it->s, sizeof it->s, "%s", s);
    if (!theme_has_font() && x >= 64 && y >= TXT_Y && y + BFONT_HEIGHT <= TXT_Y + TXT_H)
        bfont_draw_str_ex(g_txt_pix + (y - TXT_Y) * TXT_W + (x - 64), TXT_W,
                          fg, BLACK, 16, false, s);
}

/* Theme layout: text with an ARGB colour (needs FONT.PVR); a name between
   NAME_MARKs in the name colour (one item per part, the font is fixed-width) */
static void txt_argb(int x, int y, int size, uint32_t argb, const char *s)
{
    int name = 0;
    for (;;)
    {
        const char *e = strchr(s, NAME_MARK);
        int len = e ? (int)(e - s) : (int)strlen(s);
        if (len > 0 && g_nitems < MAX_ITEMS)
        {
            txt_item *it = &g_items[g_nitems++];
            it->x = (int16_t)x;
            it->y = (int16_t)y;
            it->size = (uint8_t)size;
            it->icon = -1;
            it->argb = name ? g_theme.name : argb;
            snprintf(it->s, sizeof it->s, "%.*s", len, s);
        }
        if (!e)
            break;
        x += len * size;
        name = !name;
        s = e + 1;
    }
}

/* Bytes of s holding its first cols shown characters (marks not counted) */
static int shown_bytes(const char *s, int cols)
{
    int i = 0, v = 0;
    while (s[i] && (v < cols || s[i] == NAME_MARK))
    {
        if (s[i] != NAME_MARK)
            v++;
        i++;
    }
    return i;
}

/* Theme layout: a text block line, cut to the block's width; a longer one
   ends with "..." (as in the Intro Collection's menu) */
static void txt_box(const theme_box *b, int line, uint32_t argb, const char *s)
{
    char buf[LINE_BUF];
    int cols = b->cols < COLS_MAX ? b->cols : COLS_MAX, n = shown_bytes(s, cols), k = n;
    while (s[k] == NAME_MARK)
        k++;
    if (s[k] && cols > 3)
        snprintf(buf, sizeof buf, "%.*s...", shown_bytes(s, cols - 3), s);
    else
        snprintf(buf, sizeof buf, "%.*s", n, s);
    txt_argb(b->x, b->y + line * b->row_h, b->size, argb, buf);
}

/*
 * The selected list row, when too long, scrolls like in the Intro
 * Collection's menu: 1 s still, then one character every 8 frames up to its
 * end, 1.5 s still there, and again from the start.
 */
#define SCROLL_DELAY_START  60
#define SCROLL_DELAY_STEP   8
#define SCROLL_DELAY_END    90

static int g_scroll_off, g_scroll_tick, g_scroll_at_end;

static void scroll_reset(void)
{
    g_scroll_off = g_scroll_tick = g_scroll_at_end = 0;
}

/* Once per frame for a text of len characters shown in cols; 1 = it moved */
static int scroll_step(int len, int cols)
{
    if (len <= cols)
        return 0;
    if (g_scroll_at_end)
    {
        if (++g_scroll_tick >= SCROLL_DELAY_END)
        {
            scroll_reset();
            return 1;
        }
        return 0;
    }
    if (++g_scroll_tick < (g_scroll_off == 0 ? SCROLL_DELAY_START : SCROLL_DELAY_STEP))
        return 0;
    g_scroll_tick = 0;
    if (++g_scroll_off + cols >= len)
    {
        g_scroll_off = len - cols;
        g_scroll_at_end = 1;
    }
    return 1;
}

/* Theme layout: an icon (BTN_*.PVR ...) at (x, y), size x size */
static int icon_at(int icon, int x, int y, int size)
{
    txt_item *it;
    if (g_nitems >= MAX_ITEMS || !theme_has_icon(icon))
        return 0;
    it = &g_items[g_nitems++];
    it->x = (int16_t)x;
    it->y = (int16_t)y;
    it->size = (uint8_t)size;
    it->icon = (int8_t)icon;
    it->s[0] = 0;
    return 1;
}

/* Classic layout: one row of 24 px */
static void txt_line(int row, uint32_t fg, const char *s)
{
    if (row < 0 || row >= TXT_ROWS) return;
    if (theme_has_font())
        txt_at(FONT_X, TXT_Y + row * BFONT_HEIGHT + (BFONT_HEIGHT - FONT_SIZE) / 2, FONT_SIZE, fg, s);
    else
        txt_at(68, TXT_Y + row * BFONT_HEIGHT, 12, fg, s);
}

/* Word-wrap s into at most n lines of cols characters; returns the count.
   NAME_MARKs take no room; a name cut in two is marked again on the next line. */
static int wrap(const char *s, int cols, char out[][LINE_BUF], int n)
{
    int lines = 0, open = 0;
    while (*s && lines < n)
    {
        int len, cut, i, o = 0;
        while (*s == ' ') s++;
        if (!*s)
            break;
        len = (int)strlen(s);
        cut = shown_bytes(s, cols);
        if (cut < len && s[cut] != ' ')
        {
            int c = cut;
            while (c > 0 && s[c] != ' ') c--;
            if (c > 0) cut = c;
        }
        if (open)
            out[lines][o++] = NAME_MARK;
        for (i = 0; i < cut && o < LINE_BUF - 1; i++)
        {
            if (s[i] == NAME_MARK)
                open = !open;
            out[lines][o++] = s[i];
        }
        out[lines][o] = 0;
        lines++;
        s += cut;
    }
    return lines;
}

static int notice_active(void)
{
    return g_notice[0] && timer_ms_gettime64() < g_notice_until;
}

static void notice(const char *s)
{
    snprintf(g_notice, sizeof g_notice, "%s", s);
    g_notice_until = timer_ms_gettime64() + NOTICE_MS;
    printf("notice: %s\n", s);
}

static void txt_upload(void)
{
    if (!theme_has_font())
    {
        if (notice_active())                /* plain layout: the notice on row 14 */
            txt_line(14, YELLOW, g_notice);
        pvr_txr_load(g_txt_pix, g_txt_tex, TXT_W * TXT_H * 2);
    }
}

/* ---------------------------------------------------------------------- */
/* Drawing                                                                */
/* ---------------------------------------------------------------------- */

static void quad(pvr_ptr_t tex, int tw, int th, int list, float x0, float y0,
                 float x1, float y1, float u1, float v1, uint32_t argb, float z)
{
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    pvr_vertex_t v;

    if (tex)
    {
        pvr_poly_cxt_txr(&cxt, list, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED,
                         tw, th, tex, PVR_FILTER_NEAREST);
        cxt.txr.env = PVR_TXRENV_REPLACE;
    }
    else
        pvr_poly_cxt_col(&cxt, list);
    if (list == PVR_LIST_TR_POLY)
        cxt.gen.alpha = PVR_ALPHA_ENABLE;
    pvr_poly_compile(&hdr, &cxt);
    pvr_prim(&hdr, sizeof hdr);

    v.argb = argb;
    v.oargb = 0;
    v.z = z;

    v.flags = PVR_CMD_VERTEX; v.x = x0; v.y = y0; v.u = 0.0f; v.v = 0.0f; pvr_prim(&v, sizeof v);
    v.x = x1; v.y = y0; v.u = u1; v.v = 0.0f; pvr_prim(&v, sizeof v);
    v.x = x0; v.y = y1; v.u = 0.0f; v.v = v1; pvr_prim(&v, sizeof v);
    v.flags = PVR_CMD_VERTEX_EOL; v.x = x1; v.y = y1; v.u = u1; v.v = v1; pvr_prim(&v, sizeof v);
}

static void draw_text_layer(void)
{
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    pvr_vertex_t v;
    int i;

    if (g_popup_w > 0)      /* confirmation popup: frame, then its inside */
    {
        quad(0, 0, 0, PVR_LIST_TR_POLY, g_popup_x - 2, g_popup_y - 2, g_popup_x + g_popup_w + 2,
             g_popup_y + g_popup_h + 2, 0, 0, g_theme.popup_border, 3.4f);
        quad(0, 0, 0, PVR_LIST_TR_POLY, g_popup_x, g_popup_y, g_popup_x + g_popup_w,
             g_popup_y + g_popup_h, 0, 0, g_theme.popup, 3.5f);
    }
    if (g_notice_w > 0)     /* notice: frame, then its inside, opaque (short: must read at once) */
    {
        quad(0, 0, 0, PVR_LIST_TR_POLY, g_notice_x - 2, g_notice_y - 2, g_notice_x + g_notice_w + 2,
             g_notice_y + g_notice_h + 2, 0, 0, g_theme.popup_border | ARGB_OPAQUE, 3.6f);
        quad(0, 0, 0, PVR_LIST_TR_POLY, g_notice_x, g_notice_y, g_notice_x + g_notice_w,
             g_notice_y + g_notice_h, 0, 0, g_theme.popup | ARGB_OPAQUE, 3.7f);
    }
    if (g_bar_y >= 0)       /* highlight bar behind the selected list row */
        quad(0, 0, 0, PVR_LIST_TR_POLY, g_theme.bar_x, g_bar_y - 1, g_theme.bar_x + g_theme.bar_w,
             g_bar_y + g_theme.list.row_h + 1, 0, 0, g_theme.bar, 3.5f);

    for (i = 0; i < g_nitems; i++)  /* icons: one polygon each */
        if (g_items[i].icon >= 0)
            theme_draw_icon(g_items[i].icon, g_items[i].x, g_items[i].y, g_items[i].size, 3.8f);

    if (theme_has_font())
    {
        theme_text_begin(4.0f);
        for (i = 0; i < g_nitems; i++)
            if (g_items[i].icon < 0)
                theme_text(g_items[i].x, g_items[i].y, g_items[i].size, g_items[i].argb, g_items[i].s);
        return;
    }

    /* The bfont texture is drawn additively, so its black background adds nothing. */
    pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED,
                     TXT_W, TXT_H, g_txt_tex, PVR_FILTER_NEAREST);
    cxt.gen.alpha = PVR_ALPHA_ENABLE;
    cxt.blend.src = PVR_BLEND_ONE;
    cxt.blend.dst = PVR_BLEND_ONE;
    cxt.txr.env = PVR_TXRENV_MODULATE;
    pvr_poly_compile(&hdr, &cxt);
    pvr_prim(&hdr, sizeof hdr);

    v.argb = ARGB_WHITE; v.oargb = 0; v.z = 4.0f;
    v.flags = PVR_CMD_VERTEX; v.x = 64; v.y = TXT_Y; v.u = 0; v.v = 0; pvr_prim(&v, sizeof v);
    v.x = 64 + TXT_W; v.u = 1; pvr_prim(&v, sizeof v);
    v.x = 64; v.y = TXT_Y + TXT_H; v.u = 0; v.v = 1; pvr_prim(&v, sizeof v);
    v.flags = PVR_CMD_VERTEX_EOL; v.x = 64 + TXT_W; v.u = 1; pvr_prim(&v, sizeof v);
}

static void update_lcd_texture(void)
{
    int x, y;
    /* pixel colours: THEME.INI [colors] lcd_on / lcd_off (defaults A4B49C / 222C3A) */
    int on_r = (g_theme.lcd_on >> 16) & 0xFF, on_g = (g_theme.lcd_on >> 8) & 0xFF, on_b = g_theme.lcd_on & 0xFF;
    int off_r = (g_theme.lcd_off >> 16) & 0xFF, off_g = (g_theme.lcd_off >> 8) & 0xFF, off_b = g_theme.lcd_off & 0xFF;
    vmue_get_lcd(&g_vmu, g_lcd_bits);
    for (y = 0; y < VMUE_LCD_H; y++)
        for (x = 0; x < VMUE_LCD_W; x++)
        {
            int on = (g_lcd_bits[y * LCD_ROW_BYTES + (x >> 3)] >> (7 - (x & 7))) & 1;
            uint8_t *l = &g_level[y * VMUE_LCD_W + x];
            int t = on ? 255 : 0;
            int lv = (*l * PERSIST + t * (256 - PERSIST)) >> 8;
            if (on && lv < 255 && t - lv < 4) lv = 255;
            *l = (uint8_t)lv;
            g_lcd_pix[y * LCD_TEX_W + x] = RGB565(off_r + ((on_r - off_r) * lv) / 255,
                                                  off_g + ((on_g - off_g) * lv) / 255,
                                                  off_b + ((on_b - off_b) * lv) / 255);
        }
    pvr_txr_load(g_lcd_pix, g_lcd_tex, sizeof g_lcd_pix);
}

/*
 * VMU status icons, as on the VMU's own screen under the dot matrix: file,
 * game, clock, flash (vmue_get_icons). Drawn in a strip under the emulated
 * screen, on the screen's background colour: lit icons in the pixel colour,
 * unlit ones as a faint tint (THEME.INI [icons]: show, size, gap).
 */
#define STRIP_ICONS     4       /* file, game, clock, flash */
#define STRIP_ICON_PX   16      /* each icon's art, side by side in one texture */
#define STRIP_TEX_W     (STRIP_ICONS * STRIP_ICON_PX)
#define ICON_UNLIT      40      /* unlit icons: 40/255 of the pixel colour */

static const char *const g_vmu_icon_art[STRIP_ICONS][STRIP_ICON_PX] = {
    {   /* file */
        "..##########....", "..#........##...", "..#........#.#..", "..#........####.",
        "..#...........#.", "..#.#######...#.", "..#...........#.", "..#.#######...#.",
        "..#...........#.", "..#.#######...#.", "..#...........#.", "..#.#####.....#.",
        "..#...........#.", "..#...........#.", "..#############.", "................" },
    {   /* game */
        ".##############.", ".#............#.", ".#......#.....#.", ".#.....###....#.",
        ".#....#####...#.", ".#...#######..#.", ".#..#########.#.", ".#..#########.#.",
        ".#...##.#.##..#.", ".#......#.....#.", ".#.....###....#.", ".#............#.",
        ".#............#.", ".##############.", "................", "................" },
    {   /* clock */
        ".....######.....", "...##......##...", "..#....#.....#..", ".#.....#......#.",
        ".#.....#......#.", "#......#.......#", "#......#.......#", "#......####....#",
        "#..............#", "#..............#", ".#............#.", ".#............#.",
        "..#..........#..", "...##......##...", ".....######.....", "................" },
    {   /* flash */
        ".........####...", "........####....", ".......####.....", "......####......",
        ".....####.......", "....##########..", "...##########...", ".......####.....",
        "......####......", ".....####.......", "....####........", "...###..........",
        "..##............", ".#..............", "................", "................" },
};
static const vmue_u8 g_vmu_icon_bit[STRIP_ICONS] = { VMUE_ICON_FILE, VMUE_ICON_GAME, VMUE_ICON_CLOCK, VMUE_ICON_FLASH };

static pvr_ptr_t  g_icons_tex;
static uint16_t   g_icons_pix[STRIP_TEX_W * STRIP_ICON_PX] __attribute__((aligned(CACHE_LINE)));
static int        g_icons_state = -1;      /* last mask uploaded, -1 = none */
static int        g_strip;                 /* icon strip height (gap + size), 0 = hidden */

static uint16_t argb_to_565(uint32_t c, uint32_t d, int mix)   /* mix/255 of d over c */
{
    int r = (int)((c >> 16) & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)(c & 0xFF);
    r += (((int)((d >> 16) & 0xFF) - r) * mix) / 255;
    g += (((int)((d >> 8) & 0xFF) - g) * mix) / 255;
    b += (((int)(d & 0xFF) - b) * mix) / 255;
    return RGB565(r, g, b);
}

static void update_icons_texture(void)
{
    int state = vmue_get_icons(&g_vmu), i, x, y;
    uint16_t bg = argb_to_565(g_theme.lcd_off, g_theme.lcd_on, 0);
    uint16_t on = argb_to_565(g_theme.lcd_off, g_theme.lcd_on, 255);
    uint16_t off = argb_to_565(g_theme.lcd_off, g_theme.lcd_on, ICON_UNLIT);

    if (!g_strip || state == g_icons_state)
        return;
    g_icons_state = state;
    if (!g_icons_tex)
        g_icons_tex = pvr_mem_malloc(sizeof g_icons_pix);
    for (i = 0; i < STRIP_ICONS; i++)
        for (y = 0; y < STRIP_ICON_PX; y++)
            for (x = 0; x < STRIP_ICON_PX; x++)
                g_icons_pix[y * STRIP_TEX_W + i * STRIP_ICON_PX + x] = g_vmu_icon_art[i][y][x] == '#'
                    ? ((state & g_vmu_icon_bit[i]) ? on : off) : bg;
    pvr_txr_load(g_icons_pix, g_icons_tex, sizeof g_icons_pix);
}

/* The strip (opaque list): background under the screen, then the 4 icons
   spread over the screen's width. */
static void draw_icons_strip(void)
{
    float w = VMUE_LCD_W * LCD_SCALE, y0 = LCD_Y + VMUE_LCD_H * LCD_SCALE;
    float sz = (float)g_theme.icons_size;
    int i;
    if (!g_strip || !g_icons_tex)
        return;
    quad(0, 0, 0, PVR_LIST_OP_POLY, LCD_X, y0, LCD_X + w, y0 + g_strip, 0, 0, g_theme.lcd_off, 3.0f);
    for (i = 0; i < STRIP_ICONS; i++)
    {
        float cx = LCD_X + w * (2 * i + 1) / (2.0f * STRIP_ICONS), iy = y0 + g_strip - sz;
        pvr_poly_cxt_t cxt;
        pvr_poly_hdr_t hdr;
        pvr_vertex_t v;
        pvr_poly_cxt_txr(&cxt, PVR_LIST_OP_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED,
                         STRIP_TEX_W, STRIP_ICON_PX, g_icons_tex, PVR_FILTER_NEAREST);
        cxt.txr.env = PVR_TXRENV_REPLACE;
        pvr_poly_compile(&hdr, &cxt);
        pvr_prim(&hdr, sizeof hdr);
        v.argb = ARGB_WHITE; v.oargb = 0; v.z = 3.5f;
        v.flags = PVR_CMD_VERTEX;     v.x = cx - sz / 2; v.y = iy;      v.u = i / (float)STRIP_ICONS;       v.v = 0; pvr_prim(&v, sizeof v);
        v.x = cx + sz / 2; v.u = (i + 1) / (float)STRIP_ICONS;                                                   pvr_prim(&v, sizeof v);
        v.x = cx - sz / 2; v.y = iy + sz; v.u = i / (float)STRIP_ICONS; v.v = 1;                                 pvr_prim(&v, sizeof v);
        v.flags = PVR_CMD_VERTEX_EOL; v.x = cx + sz / 2; v.u = (i + 1) / (float)STRIP_ICONS;                     pvr_prim(&v, sizeof v);
    }
}

/*
 * Show a 48x32 picture on the VMU in the first slot of every controller
 * (A1, B1, C1, D1). Each port remembers what it was last sent, so a VMU
 * plugged in later gets the picture too, and unchanged ports cost nothing.
 */
static void send_to_vmus(const uint8_t bits[VMUE_LCD_BYTES], int force)
{
    uint8_t rot[VMUE_LCD_BYTES];
    int i, port;

    /* A VMU sits upside down in the controller: rotate 180 degrees
     * (reverse the byte order and the bits in each byte). */
    for (i = 0; i < VMUE_LCD_BYTES; i++)
    {
        uint8_t b = bits[i];
        b = (uint8_t)(((b & 0xF0) >> 4) | ((b & 0x0F) << 4));
        b = (uint8_t)(((b & 0xCC) >> 2) | ((b & 0x33) << 2));
        b = (uint8_t)(((b & 0xAA) >> 1) | ((b & 0x55) << 1));
        rot[VMUE_LCD_BYTES - 1 - i] = b;
    }
    for (port = 0; port < 4; port++)
    {
        maple_device_t *dev = maple_enum_dev(port, 1);
        if (!dev || !(dev->info.functions & MAPLE_FUNC_LCD))
        {
            g_sent_ok[port] = 0;            /* resend when one is plugged in */
            continue;
        }
        if (!force && g_sent_ok[port] && memcmp(g_sent_bits[port], bits, VMUE_LCD_BYTES) == 0)
            continue;
        g_sent_ok[port] = vmu_draw_lcd(dev, rot) == MAPLE_EOK;
        if (g_sent_ok[port])
            memcpy(g_sent_bits[port], bits, VMUE_LCD_BYTES);
    }
}

/* Mirror the emulated LCD, at most ~20 times/s. */
static void mirror_to_real_vmu(void)
{
    uint64_t now = timer_ms_gettime64();
    if (now - g_last_vmu_send < VMU_SEND_MS)
        return;
    g_last_vmu_send = now;
    send_to_vmus(g_lcd_bits, 0);
}

/* No program running (splash, file list, menu, About): the theme's VMU
   icon (VMUICON.bmp), or a blank screen without one. Sent again only to a
   VMU plugged in since (see send_to_vmus), at most ~20 times/s. */
static void icon_to_real_vmus(int force)
{
    static const uint8_t blank[VMUE_LCD_BYTES];
    const uint8_t *icon = theme_vmu_icon();
    uint64_t now = timer_ms_gettime64();
    if (!force && now - g_last_vmu_send < VMU_SEND_MS)
        return;
    g_last_vmu_send = now;
    send_to_vmus(icon ? icon : blank, force);
}

/* Blank every VMU screen (leaving PotatoDC). */
static void clear_real_vmus(void)
{
    static const uint8_t blank[VMUE_LCD_BYTES];
    send_to_vmus(blank, 1);
}

/* ---------------------------------------------------------------------- */
/* Audio                                                                  */
/* ---------------------------------------------------------------------- */

static void *audio_cb(snd_stream_hnd_t hnd, int bytes_req, int *bytes_got)
{
    int want = bytes_req / 2, n = 0;
    (void)hnd;
    if (want > (int)(sizeof g_abuf / 2))
        want = sizeof g_abuf / 2;
    if (g_playing)
        n = (int)vmue_audio_read(&g_vmu, g_abuf, (vmue_u32)want);
    if (g_muted)
        n = 0;                              /* drained anyway, so unmuting stays in sync */
    if (n < want)
        memset(g_abuf + n, 0, (size_t)(want - n) * 2);
    if (g_beep_len)                         /* end-of-copy beep */
    {
        int i;
        for (i = 0; i < want && g_beep_pos < g_beep_len; i++)
        {
            int s = g_abuf[i] + g_beep[g_beep_pos++];
            g_abuf[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
        }
        if (g_beep_pos >= g_beep_len)
            g_beep_len = 0;
    }
    *bytes_got = want * 2;
    return g_abuf;
}

/* ---------------------------------------------------------------------- */
/* Copy to a real VMU                                                     */
/* ---------------------------------------------------------------------- */
/*
 * plan_copy() only reads the memory card and decides whether the file fits;
 * nothing is written until the user confirms and do_copy() runs.
 *
 * Game files need the contiguous blocks 0..n-1 (the BIOS runs them straight
 * from flash) and a VMU holds a single game. Data files go anywhere.
 */

#define VMU_GAME_MAX_BLOCKS 128     /* a game must fit flash bank 0 (64 KB) */
#define VMU_DIR_ENTRIES_PER_BLOCK (VMU_BLOCK_SIZE / (int)sizeof(vmu_dir_t))

typedef struct
{
    int             ok;             /* 1 = can be written */
    maple_device_t *dev;
    char            where[3];       /* "A1" */
    char            fname[VMU_FILENAME_SIZE + 1];
    int             game;
    int             nocopy;
    int             fixed_type;     /* VMI said data, file is laid out as a game */
    int             overwrite;
    int             blocks;
    int             free_blocks;
    int             meta_blocks;    /* directory + FAT blocks (progress) */
    char            line[4][LINE_BUF];
    uint8_t        *buf;            /* padded to whole blocks */
} copy_plan;

static copy_plan g_copy;
static int       g_copy_screen;     /* 0 none, 1 confirm, 2 result */

static void copy_free(void)
{
    free(g_copy.buf);
    memset(&g_copy, 0, sizeof g_copy);
}

/* The VMU chosen in the menu (VMU: Auto = the first one found) */
static maple_device_t *find_memcard(char where[3])
{
    return save_card(where);
}

static void plan_copy(const vms_file *f)
{
    copy_plan *c = &g_copy;
    uint8_t *vms = NULL, *vmi = NULL;
    long vms_n, vmi_n;
    char vmi_path[256];
    vmu_root_t root;
    uint16_t *fat = NULL;
    vmu_dir_t *ents = NULL;
    int nents = 0, i, mode = 0, replaced_blocks = 0, used_entries;
    vmue_dci_info dci;

    copy_free();
    snprintf(c->line[0], sizeof c->line[0], "\001%.60s\001", f->desc);

    vms_n = load_program(f->path, &vms, &dci);
    if (vms_n <= 0) { strcpy(c->line[1], "Cannot read the file."); goto out; }

    /* VMI: VMU file name (VMI_FILENAME) and mode (VMI_MODE);
       a DCI carries the same in its directory entry */
    vmi_n = -1;
    if (!dci.type)
    {
        vmi_path_of(f->path, vmi_path, sizeof vmi_path);
        vmi_n = load_file(vmi_path, &vmi);
    }
    if (dci.type)
    {
        memcpy(c->fname, dci.name, VMU_FILENAME_SIZE);
        mode = (dci.type == VMUE_FILE_GAME ? VMI_MODE_GAME : 0)
             | (dci.copy_protect == VMUE_COPY_PROTECTED ? VMI_MODE_NOCOPY : 0);
    }
    else if (vmi_n >= VMI_SIZE)
    {
        memcpy(c->fname, vmi + VMI_FILENAME, VMU_FILENAME_SIZE);
        mode = vmi[VMI_MODE] | (vmi[VMI_MODE + 1] << 8);
    }
    else
    {
        /* No VMI: name from the file name, type from the layout */
        for (i = 0; i < VMU_FILENAME_SIZE && f->name[i] && f->name[i] != '.'; i++)
            c->fname[i] = (char)toupper((unsigned char)f->name[i]);
        mode = vmue_looks_like_game(vms, (vmue_u32)vms_n) ? VMI_MODE_GAME : 0;
    }
    c->fname[VMU_FILENAME_SIZE] = 0;
    c->game = (mode & VMI_MODE_GAME) != 0;
    c->nocopy = (mode & VMI_MODE_NOCOPY) != 0;
    if (!c->game && vmue_looks_like_game(vms, (vmue_u32)vms_n))
    {
        c->game = 1;
        c->fixed_type = 1;
    }
    c->blocks = (int)((vms_n + VMU_BLOCK_SIZE - 1) / VMU_BLOCK_SIZE);

    c->buf = (uint8_t *)calloc((size_t)c->blocks, VMU_BLOCK_SIZE);
    if (!c->buf) { strcpy(c->line[1], "Out of memory."); goto out; }
    memcpy(c->buf, vms, (size_t)vms_n);
    if (g_playing && !strcmp(f->path, g_cur.path))
    {
        /* the program that is playing: copy it with its saves */
        uint32_t cur_n;
        const uint8_t *cur = save_current(&g_vmu, &cur_n);
        if (cur)
            memcpy(c->buf, cur, (size_t)c->blocks * VMU_BLOCK_SIZE);
    }

    snprintf(c->line[1], sizeof c->line[1], "\001%.12s\001  %.4s, %d block%.1s", c->fname,
             c->game ? "game" : "data", c->blocks, c->blocks > 1 ? "s" : "");

    if (c->game && c->blocks > VMU_GAME_MAX_BLOCKS)
    {
        snprintf(c->line[2], sizeof c->line[2], "Too big for a VMU game (max %d).", VMU_GAME_MAX_BLOCKS);
        goto out;
    }

    c->dev = find_memcard(c->where);
    if (!c->dev)
    {
        if (save_get_card())
            snprintf(c->line[2], sizeof c->line[2], "No VMU in %s (menu: VMU).", save_card_name(save_get_card()));
        else
            strcpy(c->line[2], "No VMU / memory card found.");
        goto out;
    }

    if (vmufs_root_read(c->dev, &root) < 0)
    {
        snprintf(c->line[2], sizeof c->line[2], "VMU %.2s: cannot read it.", c->where);
        goto out;
    }
    for (i = 0; i < VMUE_FORMATTED_LEN; i++)
        if (root.magic[i] != VMUE_FORMATTED)
        {
            snprintf(c->line[2], sizeof c->line[2], "VMU %.2s is not formatted.", c->where);
            goto out;
        }

    fat = (uint16_t *)malloc((size_t)root.fat_size * VMU_BLOCK_SIZE);
    if (!fat || vmufs_fat_read(c->dev, &root, fat) < 0)
    {
        snprintf(c->line[2], sizeof c->line[2], "VMU %.2s: cannot read the FAT.", c->where);
        goto out;
    }
    if (vmufs_readdir(c->dev, &ents, &nents) < 0)
    {
        ents = NULL;
        nents = 0;
    }

    /* Existing files: same name (replace it) or another game (refuse) */
    used_entries = 0;
    for (i = 0; i < nents; i++)
    {
        if (ents[i].filetype == 0)
            continue;
        used_entries++;
        if (strncmp(ents[i].filename, c->fname, VMU_FILENAME_SIZE) == 0)
        {
            if ((ents[i].filetype == VMUE_FILE_GAME) != c->game)
            {
                snprintf(c->line[2], sizeof c->line[2], "\001%.12s\001 exists with another type.", c->fname);
                goto out;
            }
            c->overwrite = 1;
            replaced_blocks = ents[i].filesize;
        }
        else if (c->game && ents[i].filetype == VMUE_FILE_GAME)
        {
            snprintf(c->line[2], sizeof c->line[2], "VMU %.2s already has a game:", c->where);
            snprintf(c->line[3], sizeof c->line[3], "\001%.12s\001. Delete it first.", ents[i].filename);
            goto out;
        }
    }

    c->free_blocks = vmufs_fat_free(&root, fat);
    c->meta_blocks = root.dir_size + root.fat_size;
    if (!c->overwrite && used_entries >= root.dir_size * VMU_DIR_ENTRIES_PER_BLOCK)
    {
        snprintf(c->line[2], sizeof c->line[2], "VMU %.2s: directory is full.", c->where);
        goto out;
    }

    if (c->game)
    {
        /* Blocks 0..n-1 must be free (or belong to the game being replaced,
           which always starts at block 0). */
        for (i = 0; i < c->blocks; i++)
            if (fat[i] != VMU_FAT_UNALLOCATED && !(c->overwrite && i < replaced_blocks))
            {
                snprintf(c->line[2], sizeof c->line[2], "VMU %.2s: block %d is used by", c->where, i);
                strcpy(c->line[3], "a save file; a game needs 0-n free.");
                goto out;
            }
    }
    else if (c->free_blocks + replaced_blocks < c->blocks)
    {
        snprintf(c->line[2], sizeof c->line[2], "VMU %.2s: %d blocks free, need %d.",
                 c->where, c->free_blocks + replaced_blocks, c->blocks);
        goto out;
    }

    snprintf(c->line[2], sizeof c->line[2], "VMU %.2s: %d blocks free.", c->where, c->free_blocks);
    /* the VMI marks it as data, but it is laid out as a game (PNA): it is
       copied as a game, else the VMU could not start it */
    strcpy(c->line[3], c->overwrite ? "Replaces the file already there."
                     : c->fixed_type ? "Copied as a game (its VMI says data)." : "");
    c->ok = 1;

out:
    free(vms);
    free(vmi);
    free(fat);
    free(ents);
}

/* ---------------------------------------------------------------------- */
/* Copy progress and beep                                                 */
/* ---------------------------------------------------------------------- */
/*
 * vmufs_write() / vmufs_read() write and read the whole file in one call
 * (several seconds on a real VMU). The link wraps KOS' vmu_block_write() and
 * vmu_block_read() (-Wl,--wrap, see the Makefile): while a copy runs, each
 * 512-byte block moves the progress on and draws a frame, so the screen
 * shows the percentage instead of looking frozen.
 */

static int        g_prog_active;     /* a copy is running */
static int        g_prog_done, g_prog_total, g_prog_verify;
static uint64_t   g_prog_last;

static void render_frame(void);
static void redraw(void);

static int progress_pct(void)
{
    int pct = g_prog_total ? g_prog_done * 100 / g_prog_total : 0;
    return pct > 99 ? 99 : pct;
}

static void progress_step(void)
{
    uint64_t now;
    if (!g_prog_active)
        return;
    g_prog_done++;
    now = timer_ms_gettime64();
    if (now - g_prog_last < PROG_UPDATE_MS)
        return;
    g_prog_last = now;
    snprintf(g_copy.line[2], sizeof g_copy.line[2], "%s... %d%%",
             g_prog_verify ? "Verifying" : "Writing", progress_pct());
    strcpy(g_copy.line[3], "Do not remove the VMU.");
    redraw();
    render_frame();
}

int __real_vmu_block_write(maple_device_t *dev, uint16_t blocknum, const uint8_t *buffer);
int __real_vmu_block_read(maple_device_t *dev, uint16_t blocknum, uint8_t *buffer);

int __wrap_vmu_block_write(maple_device_t *dev, uint16_t blocknum, const uint8_t *buffer)
{
    int rv = __real_vmu_block_write(dev, blocknum, buffer);
    progress_step();
    return rv;
}

int __wrap_vmu_block_read(maple_device_t *dev, uint16_t blocknum, uint8_t *buffer)
{
    int rv = __real_vmu_block_read(dev, blocknum, buffer);
    progress_step();
    return rv;
}

/* Progress bar under the copy text (TR list) */
static void draw_progress_bar(void)
{
    float x0, x1, y, fill;
    float h = 12;
    if (!g_prog_active)
        return;
    if (g_panels) { x0 = g_theme.prog_x; x1 = x0 + g_theme.prog_w; y = g_theme.prog_y; h = g_theme.prog_h; }
    else          { x0 = 68;  x1 = 572; y = TXT_Y + 8 * BFONT_HEIGHT; }
    fill = x0 + (x1 - x0) * progress_pct() / 100.0f;
    quad(0, 0, 0, PVR_LIST_TR_POLY, x0, y, x1, y + h, 0, 0, g_theme.prog_back, 3.6f);
    if (fill > x0)
        quad(0, 0, 0, PVR_LIST_TR_POLY, x0, y, fill, y + h, 0, 0, g_theme.prog_color, 3.7f);
}

/*
 * End-of-copy beep, only with the sound on. It comes from the VMU that
 * received the copy, as Dreamcast games do (vmu_beep_raw: one short beep when
 * the copy is verified, three when it failed), or, for a memory card without
 * a beeper, from the TV: mixed into the sound stream by audio_cb(), two
 * rising notes or one low note.
 */
#define VBEEP_TONE   0x000065F0u            /* period 0xF0, the KOS example's beep */
#define VBEEP_ON_MS  120
#define VBEEP_GAP_MS 90
static int      g_vbeep_port = -1, g_vbeep_unit, g_vbeep_count, g_vbeep_on;
static uint64_t g_vbeep_t0;

/* Called every frame: turns the VMU's beeper on and off on time */
static void vmu_beep_poll(void)
{
    maple_device_t *dev;
    uint64_t t;
    int k, want;
    if (g_vbeep_port < 0)
        return;
    dev = maple_enum_dev(g_vbeep_port, g_vbeep_unit);
    if (!dev || !(dev->info.functions & MAPLE_FUNC_CLOCK))
    {
        g_vbeep_port = -1;                  /* unplugged meanwhile */
        return;
    }
    t = timer_ms_gettime64() - g_vbeep_t0;
    k = (int)(t / (VBEEP_ON_MS + VBEEP_GAP_MS));
    want = k < g_vbeep_count && t % (VBEEP_ON_MS + VBEEP_GAP_MS) < VBEEP_ON_MS;
    if (want != g_vbeep_on && vmu_beep_raw(dev, want ? VBEEP_TONE : 0) == MAPLE_EOK)
        g_vbeep_on = want;                  /* else (busy) again next frame */
    if (k >= g_vbeep_count && !g_vbeep_on)
        g_vbeep_port = -1;
}

static void beep_tone(int *pos, int hz, int ms, int amp)
{
    int i, n = AUDIO_RATE * ms / 1000, fade = AUDIO_RATE / 200;     /* 5 ms fades */
    for (i = 0; i < n && *pos < BEEP_MAX; i++, (*pos)++)
    {
        int env = amp;
        if (i < fade) env = amp * i / fade;
        if (n - i < fade) env = amp * (n - i) / fade;
        /* square wave, softened by the fades: a VMU-like beep */
        g_beep[*pos] = (int16_t)((((i * hz * 2) / AUDIO_RATE) & 1) ? env : -env);
    }
}

static void beep(int ok)
{
    int pos = 0;
    g_beep_len = 0;                         /* stop the one playing, if any */
    memset(g_beep, 0, sizeof g_beep);
    if (ok)
    {
        beep_tone(&pos, 1047, 90, 5000);    /* C6 */
        pos += AUDIO_RATE * 30 / 1000;      /* short gap of silence */
        beep_tone(&pos, 1568, 150, 5000);   /* G6 */
    }
    else
        beep_tone(&pos, 220, 350, 6000);
    g_beep_pos = 0;
    g_beep_len = pos;
}

/* count short beeps from dev; 0 if it has no beeper */
static int vmu_beep_start(maple_device_t *dev, int count)
{
    if (!dev || !(dev->info.functions & MAPLE_FUNC_CLOCK))
        return 0;
    if (g_vbeep_port >= 0 && g_vbeep_on)    /* one still beeping: stop it first */
    {
        maple_device_t *old = maple_enum_dev(g_vbeep_port, g_vbeep_unit);
        if (old)
            vmu_beep_raw(old, 0);
    }
    g_vbeep_port = dev->port;
    g_vbeep_unit = dev->unit;
    g_vbeep_count = count;
    g_vbeep_on = 0;
    g_vbeep_t0 = timer_ms_gettime64();
    vmu_beep_poll();
    return 1;
}

/* The end of a copy to dev: a beep there (or on the TV), sound on only */
static void copy_beep(maple_device_t *dev, int ok)
{
    if (g_muted)
        return;
    if (!vmu_beep_start(dev, ok ? 1 : 3))
        beep(ok);                           /* no beeper: the TV */
}

static void tv_filter_poll(void);

/* One frame: sound, LCD, background, VMU screen, text. Also called while
   the VMU is being written (progress), from the vmu_block_* wrappers. */
static void render_frame(void)
{
    if (g_stream != SND_STREAM_INVALID)
        snd_stream_poll(g_stream);
    vmu_beep_poll();

    pvr_wait_ready();
    tv_filter_poll();                       /* a TV filter change, between two frames */
    if (g_playing)
    {
        update_lcd_texture();
        update_icons_texture();
        if (!g_copy_screen)                 /* the VMU may be busy with a copy */
            mirror_to_real_vmu();
    }
    else if (!g_copy_screen)
        icon_to_real_vmus(0);
    pvr_scene_begin();
    pvr_list_begin(PVR_LIST_OP_POLY);
    if (!theme_draw_background(g_copy_screen ? BG_MENU : g_menu == 2 ? BG_ABOUT : g_menu ? BG_MENU
                               : g_playing ? BG_PLAY : BG_MENU, 1.0f))
        quad(0, 0, 0, PVR_LIST_OP_POLY, 0, 0, SCREEN_W, SCREEN_H, 0, 0, PLAIN_BG_ARGB, 1.0f);
    if (g_playing && !g_copy_screen && !g_menu)
    {
        quad(0, 0, 0, PVR_LIST_OP_POLY, LCD_X - g_bezel, LCD_Y - g_bezel,
             LCD_X + VMUE_LCD_W * LCD_SCALE + g_bezel, LCD_Y + VMUE_LCD_H * LCD_SCALE + g_strip + g_bezel,
             0, 0, g_bezel_argb, 2.0f);
        draw_icons_strip();
        quad(g_lcd_tex, LCD_TEX_W, LCD_TEX_H, PVR_LIST_OP_POLY, LCD_X, LCD_Y,
             LCD_X + VMUE_LCD_W * LCD_SCALE, LCD_Y + VMUE_LCD_H * LCD_SCALE,
             (float)VMUE_LCD_W / LCD_TEX_W, 1.0f, ARGB_WHITE, 3.0f);
    }
    pvr_list_finish();
    pvr_list_begin(PVR_LIST_TR_POLY);
    draw_progress_bar();
    draw_text_layer();
    pvr_list_finish();
    pvr_scene_finish();
}

static void do_copy(void)
{
    copy_plan *c = &g_copy;
    int flags = (c->game ? VMUFS_VMUGAME : 0) | (c->nocopy ? VMUFS_NOCOPY : 0)
              | (c->overwrite ? VMUFS_OVERWRITE : 0);
    int rv, size = c->blocks * VMU_BLOCK_SIZE, outsize = 0;
    void *back = NULL;

    c->ok = 0;
    /* Block transfers: each call reads the root, directory and FAT first;
       the write then writes the data, the directory and the FAT; the check
       reads the data back. */
    g_prog_total = 2 * c->blocks + 2 * c->meta_blocks + 4;   /* 188 for noice (78 blocks) in Flycast */
    g_prog_done = 0;
    g_prog_verify = 0;
    g_prog_last = 0;
    g_prog_active = 1;
    rv = vmufs_write(c->dev, c->fname, c->buf, size, flags);
    if (rv < 0)
    {
        g_prog_active = 0;
        snprintf(c->line[2], sizeof c->line[2], "Write failed (error %d).", rv);
        strcpy(c->line[3], "");
        copy_beep(c->dev, 0);
        return;
    }
    /* Read it back to be sure */
    g_prog_verify = 1;
    rv = vmufs_read(c->dev, c->fname, &back, &outsize);
    g_prog_active = 0;
    if (rv < 0 || outsize < size
        || memcmp(back, c->buf, (size_t)size) != 0)
    {
        strcpy(c->line[2], "Written, but the read-back differs!");
        strcpy(c->line[3], "");
    }
    else
    {
        snprintf(c->line[2], sizeof c->line[2], "Copied to VMU %.2s and verified.", c->where);
        strcpy(c->line[3], c->game ? "Start it from the VMU's game mode." : "");
        c->ok = 1;
    }
    printf("copy: %d block transfers (estimate %d)\n", g_prog_done, g_prog_total);
    copy_beep(c->dev, c->ok);
    free(back);
}

/* ---------------------------------------------------------------------- */
/* Screens                                                                */
/* ---------------------------------------------------------------------- */

static void draw_copy_text(void)
{
    int i;
    txt_clear();
    txt_line(0, WHITE, g_copy_screen == 1 ? "Copy to VMU" : "Copy to VMU: done");
    for (i = 0; i < 4; i++)
        txt_line(2 + i, i < 2 ? WHITE : g_prog_active ? YELLOW : g_copy.ok ? GREEN : ORANGE, g_copy.line[i]);
    if (g_prog_active)
        txt_line(15, WHITE, "Please wait...");
    else if (g_copy_screen == 1 && g_copy.ok)
        txt_line(15, WHITE, "A: write   B: cancel");
    else
        txt_line(15, WHITE, "B: back");
    txt_upload();
}

static void draw_browser_text(void)
{
    int i;
    char line[80];
    const vms_file *sel;
    size_t n = strlen(g_cwd);

    txt_clear();
    txt_line(0, WHITE, "PotatoDC - VMU Emulator");
    /* path, cut on the left to fit 40 columns */
    snprintf(line, sizeof line, "%.40s", !g_cwd[0] ? "Choose a device" : n > 40 ? g_cwd + n - 40 : g_cwd);
    txt_line(1, GREY, line);

    if (g_nent == 0)
        txt_line(LIST_ROW, RED, g_cwd[0] ? "No program here." : "No device found.");
    for (i = 0; i < LIST_ROWS && g_top + i < g_nent; i++)
    {
        const dir_entry *e = &g_ent[g_top + i];
        int cur = g_top + i == g_sel;
        snprintf(line, sizeof line, "%c %s%.36s", cur ? '>' : ' ', e->dir && strcmp(e->name, "..") && g_cwd[0] ? "/" : "", e->name);
        txt_line(LIST_ROW + i, cur ? YELLOW : e->dir ? LIGHT : WHITE, line);
    }

    sel = selected_file();
    if (sel)
        txt_line(13, YELLOW, sel->desc);
    txt_line(14, GREY, sel ? "A: start  B: back  START: menu" : "A: open  B: back  START: menu");
    snprintf(line, sizeof line, "Sound %s, exit to %s", g_muted ? "off" : "on", exit_target_name());
    txt_line(15, GREY, line);
    txt_upload();
}

static void draw_play_text(void)
{
    char line[80];
    txt_clear();
    txt_line(13, WHITE, g_cur.desc);
    txt_line(14, GREY, "X: SLEEP  Y: MODE  START: menu");
    snprintf(line, sizeof line, "Sound %s  %s", g_muted ? "off" : "on", save_status());
    txt_line(15, GREY, line);
    txt_upload();
}

/* ---- Theme layout (MAIN + FONT): positions from THEME.INI ------------- */

typedef struct
{
    int         icon;               /* ICON_*, or -1 */
    const char *key;                /* text shown when the theme has no icon */
    const char *label;
} help_item;

/* Help bar: icon + label for each item, left to right from [help] x, y.
   An item with an empty label shares the next item's label: its icon is
   drawn right before the next one (D-pad, A, B: "VMU buttons"). Without
   the icon, the button's name is written instead ("A:"). */
static void help_bar(const help_item *items, int n)
{
    const theme_box *h = &g_theme.help;
    int x = h->x, i, isz = g_theme.help_icon;
    int ty = h->y + (isz - h->size) / 2;            /* text centred on the icons */
    for (i = 0; i < n; i++)
    {
        int grouped = !items[i].label[0];
        if (items[i].icon >= 0 && icon_at(items[i].icon, x, h->y, isz))
            x += isz + (grouped ? 2 : 4);
        else
        {
            char k[16];
            snprintf(k, sizeof k, grouped ? "%s," : "%s:", items[i].key);
            txt_argb(x, ty, h->size, g_theme.highlight, k);
            x += (int)strlen(k) * h->size + (grouped ? h->size / 2 : 0);
        }
        if (grouped)
            continue;
        txt_argb(x, ty, h->size, g_theme.light, items[i].label);
        x += (int)strlen(items[i].label) * h->size + g_theme.help_gap;
    }
}

/* Info panel (lines 0 = hidden) */
static void panel_sound_exit(const theme_box *b, int show_exit)
{
    if (b->lines < 1)
        return;
    txt_box(b, 0, g_theme.dim, "Sound:");
    txt_box(b, 1, g_theme.highlight, g_muted ? "off" : "on");
    if (show_exit && b->lines >= 5)
    {
        txt_box(b, 3, g_theme.dim, "Exit to:");
        txt_box(b, 4, g_theme.highlight, exit_target_name());
    }
}

static void panel_description(const char *desc, int max_lines)
{
    char lines[6][LINE_BUF];
    const theme_box *b = &g_theme.desc;
    int i, n;
    if (max_lines < 1)
        return;
    n = wrap(desc, b->cols, lines, max_lines < 6 ? max_lines : 6);
    for (i = 0; i < n; i++)
        txt_box(b, i, g_theme.text, lines[i]);
}

static void panel_browser(void)
{
    static const help_item help_file[] = {
        { ICON_DPAD_UD, "Pad", "Select" }, { ICON_A, "A", "Start" }, { ICON_B, "B", "Back" },
        { ICON_START, "START", "Menu" } };
    static const help_item help_dir[] = {
        { ICON_DPAD_UD, "Pad", "Select" }, { ICON_A, "A", "Open" }, { ICON_B, "B", "Back" },
        { ICON_START, "START", "Menu" } };
    const theme_box *l = &g_theme.list, *d = &g_theme.desc;
    char line[80];
    const vms_file *sel;
    size_t n = strlen(g_cwd);
    int i, cols = g_theme.title.cols;

    txt_box(&g_theme.title, 0, g_theme.text,
            !g_cwd[0] ? "PotatoDC - choose a device" : (int)n > cols ? g_cwd + n - cols : g_cwd);

    if (g_nent == 0)
        txt_box(l, 0, g_theme.error, g_cwd[0] ? "No program here." : "No device found.");
    for (i = 0; i < LIST_ROWS && g_top + i < g_nent; i++)
    {
        const dir_entry *e = &g_ent[g_top + i];
        int cur = g_top + i == g_sel;
        snprintf(line, sizeof line, "%s%s", e->dir && strcmp(e->name, "..") && g_cwd[0] ? "/" : "", e->name);
        if (cur)
        {
            g_bar_y = l->y + i * l->row_h;
            if (g_theme.cursor_x >= 0)
                icon_at(ICON_CURSOR, g_theme.cursor_x, g_bar_y + (l->row_h - 16) / 2, 16);
        }
        if (cur && (int)strlen(line) > l->cols)       /* scrolls, see scroll_step() */
        {
            char win[LINE_BUF];
            snprintf(win, sizeof win, "%.*s", l->cols < COLS_MAX ? l->cols : COLS_MAX, line + g_scroll_off);
            txt_box(l, i, g_theme.highlight, win);
        }
        else
            txt_box(l, i, cur ? g_theme.highlight : e->dir ? g_theme.light : g_theme.text, line);
    }
    if (g_theme.arrows_x >= 0)                      /* more above / below */
    {
        if (g_top > 0)
            icon_at(ICON_UP, g_theme.arrows_x, g_theme.arrow_up_y, 32);
        if (g_top + LIST_ROWS < g_nent)
            icon_at(ICON_DOWN, g_theme.arrows_x, g_theme.arrow_down_y, 32);
    }

    sel = selected_file();
    if (d->lines < 1)
        ;                                           /* no description panel */
    else if (sel)
    {
        panel_description(sel->desc, d->lines > 2 ? d->lines - 2 : 1);
        snprintf(line, sizeof line, "File: \001%s\001", sel->name);
        txt_box(d, d->lines - 1, ENTRY_COLOR, line);
    }
    else if (g_nent > 0 && g_ent[g_sel].dir)
        txt_box(d, 0, ENTRY_COLOR, !g_cwd[0] ? "Device" : !strcmp(g_ent[g_sel].name, "..") ? "Parent folder" : "Folder");
    panel_sound_exit(&g_theme.info, 1);

    {
        /* A, B, then Y: Run BIOS when a Sega BIOS is chosen, then START */
        help_item h[5];
        int k = 0;
        memcpy(h, sel ? help_file : help_dir, 3 * sizeof h[0]);
        k = 3;
        if (can_run_bios())
        {
            h[k].icon = ICON_Y; h[k].key = "Y"; h[k].label = "Run BIOS";
            k++;
        }
        h[k++] = (sel ? help_file : help_dir)[3];
        help_bar(h, k);
    }
}

static void panel_play(void)
{
    static const help_item help[] = {
        { ICON_DPAD_UD, "D-pad", "" }, { ICON_A, "A", "" }, { ICON_B, "B", "VMU buttons" },
        { ICON_X, "X", "Sleep" }, { ICON_Y, "Y", "Mode" }, { ICON_START, "START", "Menu" } };
    const theme_box *d = &g_theme.play_desc;
    char line[80];

    txt_box(&g_theme.title, 0, g_theme.text, g_cur.desc);
    if (d->lines >= 1)
        txt_box(d, 0, g_theme.light, save_status());
    if (d->lines >= 3)
        txt_box(d, 1, g_theme.dim, bios_name(g_bios_run));
    if (d->lines >= 2)
    {
        snprintf(line, sizeof line, "File: \001%s\001", g_cur.name);
        txt_box(d, d->lines - 1, ENTRY_COLOR, line);
    }
    panel_sound_exit(&g_theme.play_info, g_standalone);
    help_bar(help, 6);
}

static void panel_copy(void)
{
    static const help_item help_ask[]  = { { ICON_A, "A", "Write" }, { ICON_B, "B", "Cancel" } };
    static const help_item help_back[] = { { ICON_B, "B", "Back" } };
    static const help_item help_wait[] = { { -1, "", "Please wait..." } };
    const theme_box *c = &g_theme.copy;
    int i;

    txt_box(&g_theme.title, 0, g_theme.text, g_copy_screen == 1 ? "Copy to VMU" : "Copy to VMU: done");
    txt_argb(c->x, c->y, g_theme.font_size, g_theme.text, g_copy.line[0]);
    for (i = 1; i < 4 && i < c->lines; i++)
        txt_box(c, i, i < 2 ? g_theme.text : g_prog_active ? g_theme.highlight : g_copy.ok ? g_theme.ok : g_theme.error,
                g_copy.line[i]);
    if (g_prog_active)                               help_bar(help_wait, 1);
    else if (g_copy_screen == 1 && g_copy.ok)        help_bar(help_ask, 2);
    else                                             help_bar(help_back, 1);
}

static void leave(void);

/* ---- Menu (START) and credits ------------------------------------------ */
/*
 * START opens the menu, in the file browser and while a program plays (the
 * program pauses): Resume (Return in the browser), Reset and Stop (while
 * playing), Copy to VMU, Sound, TV filter (not on VGA), VMU, BIOS and Run
 * BIOS (normal mode), About (the credits), Exit (leave PotatoDC); see
 * menu_items().
 * Up/down choose, A selects, B or START close it.
 */
enum { MENU_RESUME, MENU_RETURN, MENU_SOUND, MENU_FILTER, MENU_VMU, MENU_BIOS, MENU_RUNBIOS, MENU_COPY,
       MENU_RESET, MENU_STOP, MENU_ABOUT, MENU_EXIT };
#define MENU_MAX 12

/*
 * TV filter. On an interlaced TV picture (composite, S-Video, RGB/SCART; not
 * VGA) KOS turns on the PowerVR's vertical smoothing, the "flicker filter":
 * each line is blended with the ones above and below, by the weights of
 * PVR_Y_COEFF (KOS: 0x8040, the line 0x80/256 = 1/2, each neighbour 0x40 =
 * 1/4), which steadies thin lines but softens small text. Medium blends half
 * as much (0xC020: 3/4, 1/8, 1/8), Sharp not at all (0xFF00: the line only).
 * Only these weights change, the scaler setup stays as KOS made it, and they
 * are written between two frames (render_frame(): tv_filter_poll()), never
 * while the PowerVR draws: written at once from the menu, it froze a console.
 */
#define TV_FILTERS 3
static int g_tv_filter = 0;                 /* 0 Sharp (the default: crisper text), 1 Medium, 2 Soft */
static int g_tv_filter_set = 2;             /* what the PowerVR has: KOS starts with Soft */
static const char *const g_tv_filter_names[3] = { "Sharp", "Medium", "Soft" };

static int tv_filter_available(void)
{
    return vid_mode && vid_mode->cable_type != CT_VGA && (vid_mode->flags & VID_INTERLACE);
}

/* Called by render_frame() after pvr_wait_ready(), before the next scene */
static void tv_filter_poll(void)
{
    static const uint32_t coeff[3] = { 0xFF00, 0xC020, 0x8040 };
    int old;
    if (g_tv_filter == g_tv_filter_set || !tv_filter_available())
        return;
    pvr_wait_render_done();                 /* the last frame is fully drawn */
    old = irq_disable();
    PVR_SET(PVR_Y_COEFF, coeff[g_tv_filter]);
    irq_restore(old);
    g_tv_filter_set = g_tv_filter;
}

/*
 * Settings kept on a VMU (POTATODC.SYS, see save.c): Sound, TV filter, VMU
 * and BIOS. Read at start-up from the first VMU that has the file; written
 * when the START menu closes, if a value changed, to that VMU (or the one
 * chosen in the menu). Each time a notice says which VMU; a save also makes
 * that VMU beep once (sound on). Payload (SET_LEN bytes):
 *   "PDCC", version 1, sound (1 = on), TV filter (0 Sharp, 1 Medium, 2 Soft),
 *   VMU (0 Auto, 1..8 A1 ... D2), BIOS (0 = the default (HLE, or the embedded dump), 1 =
 *   built-in/HLE, 2 = the dump whose version follows), 40 bytes: that version
 * The BIOS is kept by version ("v1.005 (1999/10/26)"), not by file name, so
 * it is found again on any disc or card; standalone mode leaves it alone.
 */
#define SET_MAGIC        "PDCC"
#define SET_MAGIC_LEN    4
#define SET_VERSION      4       /* offsets: */
#define SET_SOUND        5
#define SET_TV_FILTER    6
#define SET_CARD         7
#define SET_BIOS         8
#define SET_BIOS_VER     9
#define SET_BIOS_VER_LEN BIOS_VER_LEN
#define SET_LEN          (SET_BIOS_VER + SET_BIOS_VER_LEN)
#define SET_FORMAT       1       /* SET_VERSION */
#define SET_BIOS_DEFAULT 0       /* SET_BIOS */
#define SET_BIOS_HLE     1
#define SET_BIOS_DUMP    2
static uint8_t g_set_saved[SET_LEN];        /* what the VMU has (or the defaults) */
static int     g_set_port = -1, g_set_unit; /* the VMU it was loaded from / saved to */

static void settings_build(uint8_t b[SET_LEN])
{
    memset(b, 0, SET_LEN);
    memcpy(b, SET_MAGIC, SET_MAGIC_LEN);
    b[SET_VERSION] = SET_FORMAT;
    b[SET_SOUND] = (uint8_t)!g_muted;
    b[SET_TV_FILTER] = (uint8_t)g_tv_filter;
    b[SET_CARD] = (uint8_t)save_get_card();
    if (g_standalone)
        memcpy(b + SET_BIOS, g_set_saved + SET_BIOS, SET_LEN - SET_BIOS);    /* its BIOS choice stays as it was */
    else if (g_bios_sel == g_bios_auto)
        b[SET_BIOS] = SET_BIOS_DEFAULT;                  /* HLE, or the embedded dump */
    else if (g_bios_sel == 0)
        b[SET_BIOS] = SET_BIOS_HLE;                      /* built-in, over an embedded dump */
    else
    {
        b[SET_BIOS] = SET_BIOS_DUMP;
        snprintf((char *)b + SET_BIOS_VER, SET_BIOS_VER_LEN, "%s", g_bioses[g_bios_sel - 1].ver);
    }
}

/* Returns 1 if b is PotatoDC's settings (applied), 0 if not (nothing changed) */
static int settings_apply(const uint8_t *b, int n)
{
    int k;
    if (n < SET_BIOS_VER || memcmp(b, SET_MAGIC, SET_MAGIC_LEN) || b[SET_VERSION] != SET_FORMAT)
        return 0;
    g_muted = !b[SET_SOUND];
    if (b[SET_TV_FILTER] < TV_FILTERS)
        g_tv_filter = b[SET_TV_FILTER];
    save_set_card(b[SET_CARD]);
    if (g_standalone || b[SET_BIOS] == SET_BIOS_DEFAULT)
        return 1;
    if (b[SET_BIOS] == SET_BIOS_HLE)
        g_bios_sel = 0;
    else
        for (k = 0; k < g_nbios; k++)       /* that dump, if it is still there */
            if (n >= SET_LEN && g_bioses[k].ver[0] && !strncmp(g_bioses[k].ver, (const char *)b + SET_BIOS_VER, SET_BIOS_VER_LEN))
                g_bios_sel = k + 1;
    return 1;
}

/* At start-up, after the BIOS dumps are found */
static void settings_load(void)
{
    uint8_t b[SET_LEN];
    char where[3], msg[48];
    int n = settings_read(b, SET_LEN, where, &g_set_port, &g_set_unit), ok = 0;
    if (n > 0)
    {
        memset(b + n, 0, (size_t)(SET_LEN - n));
        ok = settings_apply(b, n);
        if (ok)
        {
            snprintf(msg, sizeof msg, "Settings loaded from VMU %s", where);
            notice(msg);                    /* no beep: only a save beeps */
        }
        else                                /* defaults kept; the next save replaces the file */
            printf("settings: POTATODC.SYS on VMU %s is not valid, ignored\n", where);
    }
    settings_build(g_set_saved);            /* what to compare with from now on */
    if (ok && g_standalone)                 /* its BIOS choice, kept as it is */
        memcpy(g_set_saved + 8, b + 8, SET_LEN - 8);
}

/* The START menu closed, or PotatoDC exits: write what changed */
static void settings_store(void)
{
    uint8_t b[SET_LEN];
    char where[3] = "", msg[48];
    int rv;
    settings_build(b);
    if (!memcmp(b, g_set_saved, SET_LEN))
        return;
    rv = settings_write(b, SET_LEN, where, &g_set_port, &g_set_unit);
    if (rv == 0)
    {
        memcpy(g_set_saved, b, SET_LEN);
        snprintf(msg, sizeof msg, "Settings saved to VMU %s", where);
        if (!g_muted)
            vmu_beep_start(maple_enum_dev(g_set_port, g_set_unit), 1);
    }
    else
    {
        memcpy(g_set_saved, b, SET_LEN);    /* no retry each time the menu closes */
        snprintf(msg, sizeof msg, rv == -1 ? "Settings not saved: no VMU"
                                           : "Settings not saved: VMU %s full?", where);
    }
    notice(msg);
}

/* The BIOS for the next program start or Reset: Sega's (if VMU_BIOS.BIN
   was found) or the built-in stand-ins */


static int        g_menu_sel;
static int        g_confirm = -1;    /* item waiting for START (confirm) or B (cancel) */
static int        g_credits_top;

#define CREDITS_MAX 96
static char       g_credit_lines[CREDITS_MAX][LINE_BUF];
static int        g_ncredits;
static int        g_credits_cols;    /* width they were wrapped to */

static void stop_program(void);
static int  start_bios(void);
static const vms_file *bios_image_target(void);
static void stop_program(void);

/* Run BIOS (menu, or Y in the file list): normal mode, a Sega BIOS chosen */
static int can_run_bios(void)
{
    return !g_standalone && g_bios_sel > 0;
}

/* The BIOS on the selected .VMU image, or on an empty VMU */
static void run_bios(void)
{
    const vms_file *img = bios_image_target();
    snprintf(g_bios_image, sizeof g_bios_image, "%s", img ? img->path : "");
    if (g_playing)
        save_stop(&g_vmu);                  /* writes what is not saved yet */
    if (start_bios() != 0)
        stop_program();
}
static int  start_program(void);

static const vms_file *menu_copy_target(void)
{
    if (g_bios_mode)
        return NULL;                        /* nothing to copy: the BIOS is running */
    return g_playing ? &g_cur : selected_file();
}

static int menu_items(int out[MENU_MAX])
{
    int n = 0;
    /* first what acts on the program (or the list), then the settings */
    out[n++] = g_playing ? MENU_RESUME : MENU_RETURN;   /* as B */
    if (g_playing)
        out[n++] = MENU_RESET;
    if (g_playing && !g_standalone)
        out[n++] = MENU_STOP;
    if (menu_copy_target())
        out[n++] = MENU_COPY;
    out[n++] = MENU_SOUND;
    if (tv_filter_available())              /* nothing to filter on VGA */
        out[n++] = MENU_FILTER;
    out[n++] = MENU_VMU;
    if (!g_standalone)                      /* one-program discs: their built-in BIOS only */
    {
        out[n++] = MENU_BIOS;
        if (can_run_bios())                 /* a Sega BIOS is chosen */
            out[n++] = MENU_RUNBIOS;
    }
    out[n++] = MENU_ABOUT;
    out[n++] = MENU_EXIT;
    return n;
}

static const char *menu_label(int item)
{
    switch (item)
    {
    case MENU_SOUND:   return g_muted ? "Sound: off" : "Sound: on";
    case MENU_FILTER:
        {
            static char s[24];
            snprintf(s, sizeof s, "TV filter: %s", g_tv_filter_names[g_tv_filter]);
            return s;
        }
    case MENU_VMU:
        {
            static char s[16];
            snprintf(s, sizeof s, "VMU: %s", save_card_name(save_get_card()));
            return s;
        }
    case MENU_BIOS:    return bios_name(g_bios_sel);
    case MENU_COPY:    return "Copy to VMU";
    case MENU_RESET:   return "Reset";
    case MENU_STOP:    return "Stop";
    case MENU_RESUME:  return "Resume";
    case MENU_RETURN:  return "Return";
    case MENU_RUNBIOS: return "Run BIOS";
    case MENU_ABOUT:   return "About";
    default:           return "Exit";
    }
}

static void menu_hint(int item, char *buf, size_t size)
{
    switch (item)
    {
    case MENU_SOUND:
        snprintf(buf, size, "Turn the VMU sound on or off.");
        break;
    case MENU_FILTER:
        snprintf(buf, size, "Smoothing of the TV picture: Soft steadies thin lines, Sharp gives crisper text.");
        break;
    case MENU_VMU:
        {
            char found[32];
            int n = save_cards_present(found, sizeof found);
            snprintf(buf, size, "Use VMU%s%s for saves and copies.%s %s%s%s",
                     save_get_card() ? " " : "", save_get_card() ? save_card_name(save_get_card()) : "",
                     save_get_card() ? "" : " Auto selects the first usable one.",
                     n ? "Found: " : "No VMU found.", found, n ? "." : "");
        }
        break;
    case MENU_RESET:
        if (g_bios_mode)
            snprintf(buf, size, "Restart the BIOS on an empty VMU.");
        else
            snprintf(buf, size, "Restart \001%s\001 (its progress is saved first).", g_cur.desc);
        break;
    case MENU_STOP:
        snprintf(buf, size, "Stop \001%s\001 and go back to the file list.", g_cur.desc);
        break;
    case MENU_BIOS:
        if (!g_nbios)
            snprintf(buf, size, "Use the built-in (HLE) BIOS or Sega BIOS. None found.");
        else
            snprintf(buf, size, "Use the built-in (HLE) BIOS or Sega BIOS.%s",
                     g_bios_mode ? " Built-in stops the Sega BIOS."
                     : g_playing && g_bios_sel != g_bios_run ? " Used from the next Reset." : "");
        break;
    case MENU_COPY:
        snprintf(buf, size, "Copy \001%s\001 to a real VMU%s.", menu_copy_target()->desc,
                 g_playing ? " with its saves" : "");
        break;
    case MENU_RESUME:
        snprintf(buf, size, "Go back to \001%s\001.", g_cur.desc);
        break;
    case MENU_RETURN:
        snprintf(buf, size, "Go back to the file list.");
        break;
    case MENU_RUNBIOS:
        if (bios_image_target())
            snprintf(buf, size, "Start the Sega BIOS with \001%.63s\001 as the VMU: its files and game, from MODE.%s",
                     bios_image_target()->name, g_playing ? " Stops the program." : " Nothing is saved.");
        else
            snprintf(buf, size, "Start the Sega BIOS on an empty VMU, as a real one: set the date, then MODE for its menus.%s",
                     g_playing && !g_bios_mode ? " Stops the program." : " Nothing is saved.");
        break;
    case MENU_ABOUT:
        snprintf(buf, size, "PotatoDC's version and who made it.");
        break;
    default:
        snprintf(buf, size, "Leave PotatoDC and return to %s.", exit_target_name());
    }
}

/* Credits: PotatoDC's own lines, then the theme's ABOUT.TXT, wrapped */
static void add_credit(const char *s, int cols)
{
    char lines[6][LINE_BUF];
    int i, n;
    if (!*s)
    {
        if (g_ncredits < CREDITS_MAX)
            g_credit_lines[g_ncredits++][0] = 0;
        return;
    }
    n = wrap(s, cols, lines, 6);
    for (i = 0; i < n && g_ncredits < CREDITS_MAX; i++)
        strcpy(g_credit_lines[g_ncredits++], lines[i]);
}

/* The theme puts "PotatoDC v1.000 (...)" at a fixed place on the About screen
   ([about] version_x >= 0), instead of the first line of the credits */
static int credits_version_fixed(void)
{
    return g_panels && g_theme.credits_ver_x >= 0;
}

/* How this PotatoDC was built, for the About screen: the embedded program
   (standalone mode), the embedded BIOS dump (make BIOS=, in /rd) and the
   exit routine (GinBoot), names marked. Returns the number of lines (0-3). */
#ifdef HAVE_GINBOOT
extern const char ginboot_name[];           /* build/ginboot_name.c, see the Makefile */
#endif
#define ABOUT_STATUS_MAX 3
static int about_status(char s[ABOUT_STATUS_MAX][LINE_BUF])
{
    int n = 0, k;
    if (g_standalone)
        snprintf(s[n++], LINE_BUF, "File: \001%.55s\001", g_cur.name);   /* fits LINE_BUF */
    for (k = 0; k < g_nbios; k++)
        if (!strncmp(g_bioses[k].from, "/rd/", 4))
        {
            snprintf(s[n++], LINE_BUF, "BIOS: \001Sega %s\001",
                     g_bioses[k].ver[0] ? g_bioses[k].ver : bios_file(k));
            break;
        }
#ifdef HAVE_GINBOOT
    snprintf(s[n++], LINE_BUF, "Exit: \001%s\001", ginboot_name);   /* back to the disc's menu */
#endif
    return n;
}

/* The theme puts those lines at a fixed place ([about_status] lines > 0),
   instead of in the credits */
static int about_status_fixed(void)
{
    return g_panels && g_theme.about_status.lines > 0;
}

static void build_credits(int cols)
{
    static const char *const base[] = {
        "PotatoDC",                         /* + " v1.000 (YYYYMMDD)", see below */
        "A Visual Memory Unit (VMU) emulator for the Sega Dreamcast released under the MIT license.",
        "",
        "Emulator core based on DreamPotato by Rikki Gibson (rikkigibson.github.io).",
        "",
        "C core rewrite and Dreamcast port by SiZiOUS (sizious.com).",
        "",
        "Based on ElysianVMU, libevmu and VMU BIOS disassembly by Falco Girgis (falcogirgis.net).",
        "",
        "Built with KallistiOS (cadcdev.sf.net/softprj/kos)",
        NULL
    };
    const char *t = theme_credits();
    int i;

    if (cols < 8) cols = 8;
    if (cols > COLS_MAX) cols = COLS_MAX;
    if (g_credits_cols == cols)
        return;
    g_credits_cols = cols;
    g_ncredits = 0;
    if (!credits_version_fixed())           /* else drawn apart, see panel_credits() */
    {
        char title[32];
        snprintf(title, sizeof title, "%s %s", base[0], potato_version());
        add_credit(title, cols);
    }
    add_credit(base[1], cols);
    if (!about_status_fixed())              /* else drawn apart, see panel_credits() */
    {
        char s[ABOUT_STATUS_MAX][LINE_BUF];
        int k, n = about_status(s);
        if (n)
            add_credit("", cols);
        for (k = 0; k < n; k++)
        {
            char plain[LINE_BUF];
            strip_marks(plain, sizeof plain, s[k]);
            add_credit(plain, cols);
        }
    }
    for (i = 2; base[i]; i++)
        add_credit(base[i], cols);
    if (t)                                  /* the theme's ABOUT.TXT, under a rule */
    {
        char line[160];
        memset(line, '-', (size_t)cols);
        line[cols] = 0;
        add_credit("", cols);
        add_credit(line, cols);
        add_credit("", cols);
        while (*t)
        {
            size_t n = strcspn(t, "\r\n");
            snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), t);
            add_credit(line, cols);
            t += n;
            if (*t == '\r') t++;
            if (*t == '\n') t++;
        }
    }
}

/*
 * Key repeat for up/down in the list and the menus, as in the Intro
 * Collection's menu (Manifest/maple.c): one step on the press, then after
 * 24 frames one every 6 frames, one every 3 after 84 frames, and one every
 * frame after 144. Returns 1 when the key should act this frame.
 */
#define KEYREPEAT_DELAY   24
#define KEYREPEAT_STAGE1  84
#define KEYREPEAT_RATE1    6
#define KEYREPEAT_STAGE2 144
#define KEYREPEAT_RATE2    3
#define KEYREPEAT_RATE3    1

static int key_repeat(int held, int *held_frames, int *repeat)
{
    int rate;
    if (!held)
    {
        *held_frames = *repeat = 0;
        return 0;
    }
    if (*held_frames <= KEYREPEAT_STAGE2)
        (*held_frames)++;
    if (*held_frames == 1)
        return 1;
    if (*held_frames <= KEYREPEAT_DELAY)
        return 0;
    rate = *held_frames <= KEYREPEAT_STAGE1 ? KEYREPEAT_RATE1
         : *held_frames <= KEYREPEAT_STAGE2 ? KEYREPEAT_RATE2 : KEYREPEAT_RATE3;
    if (++*repeat >= rate)
    {
        *repeat = 0;
        return 1;
    }
    return 0;
}

static void open_menu(void)
{
    g_confirm = -1;
    g_menu = 1;
    g_menu_sel = 0;
}


/* Reset, Stop, Exit, and Run BIOS over a running program: asked first */
/* MODE (Y) ended the program: asked as the menu items below. When MODE is
   pressed, the emulated VMU is copied; if the program then exits within
   MODE_GRACE_US, START leaves it and B puts the copy back (the program goes on
   as if MODE had not been pressed). Not in Run BIOS mode: MODE there goes back
   to the BIOS menu, as on a VMU. */
#define CONFIRM_MODE  100
#define CONFIRM_HLE   101                   /* Built-in/HLE chosen while Run BIOS runs */
#define MODE_GRACE_US 2000000u
static vmue_state g_mode_snap;
static uint64_t   g_mode_snap_us;           /* when it was taken, 0 = none */

static int menu_needs_confirm(int item)
{
    return item == MENU_RESET || item == MENU_STOP || item == MENU_EXIT
        || (item == MENU_RUNBIOS && g_playing);
}

static void confirm_question(int item, char *buf, size_t size)
{
    switch (item)
    {
    case MENU_RESET:
        if (g_bios_mode)
            snprintf(buf, size, "Restart the BIOS on an empty VMU?");
        else
            snprintf(buf, size, "Restart \001%s\001? Its progress is saved first.", g_cur.desc);
        break;
    case MENU_STOP:
        snprintf(buf, size, "Stop \001%s\001 and go back to the file list?", g_cur.desc);
        break;
    case MENU_RUNBIOS:
        snprintf(buf, size, "Stop \001%s\001 and start the BIOS?", g_cur.desc);
        break;
    case CONFIRM_MODE:                      /* short: the program's name can be long */
        snprintf(buf, size, "\001%s\001 is quitting (MODE). Confirm?", g_cur.desc);
        break;
    case CONFIRM_HLE:                       /* the built-in BIOS has no menus to run */
        snprintf(buf, size, "Stop the Sega BIOS and use the built-in one?");
        break;
    default:
        snprintf(buf, size, "Leave PotatoDC and return to %s?", exit_target_name());
    }
}

static void menu_do(int item);

static void menu_input(uint32_t down)
{
    int items[MENU_MAX], n = menu_items(items);
    if (g_confirm >= 0)
    {
        int item = g_confirm;
        if (down & CONT_START)
        {
            g_confirm = -1;
            menu_do(item);
        }
        else if (down & CONT_B)
        {
            g_confirm = -1;
            if (item == CONFIRM_MODE)
            {
                /* back to the moment MODE was pressed; flash_writes keeps its
                   count, so the save logic (save.c) still sees what the
                   program wrote since, if anything */
                vmue_u32 writes = g_vmu.flash_writes;
                g_vmu = g_mode_snap;
                g_vmu.flash_writes = writes;
                g_mode_snap_us = 0;
                g_menu = 0;
            }
        }
        return;                             /* nothing else while it asks */
    }
    if (g_menu_sel >= n)
        g_menu_sel = n - 1;
    if ((down & CONT_DPAD_UP) && g_menu_sel > 0)       g_menu_sel--;
    if ((down & CONT_DPAD_DOWN) && g_menu_sel < n - 1) g_menu_sel++;
    if (down & (CONT_B | CONT_START))
    {
        g_menu = 0;
        return;
    }
    if (items[g_menu_sel] == MENU_SOUND && (down & (CONT_DPAD_LEFT | CONT_DPAD_RIGHT | CONT_A)))
    {
        g_muted = !g_muted;
        return;
    }
    if (items[g_menu_sel] == MENU_FILTER && (down & (CONT_DPAD_LEFT | CONT_DPAD_RIGHT | CONT_A)))
    {
        /* Sharp, Medium, Soft, both ways; seen at once */
        g_tv_filter = (g_tv_filter + ((down & CONT_DPAD_LEFT) ? TV_FILTERS - 1 : 1)) % TV_FILTERS;
        return;                             /* applied by the next frame */
    }
    if (items[g_menu_sel] == MENU_VMU && (down & (CONT_DPAD_LEFT | CONT_DPAD_RIGHT | CONT_A)))
    {
        /* Auto, A1, A2, B1 ... D2, both ways */
        save_set_card((save_get_card() + ((down & CONT_DPAD_LEFT) ? 8 : 1)) % 9);
        return;
    }
    if (items[g_menu_sel] == MENU_BIOS && (down & (CONT_DPAD_LEFT | CONT_DPAD_RIGHT | CONT_A)))
    {
        if (g_nbios)                        /* for the next start / Reset */
        {
            int sel = (g_bios_sel + ((down & CONT_DPAD_LEFT) ? g_nbios : 1)) % (g_nbios + 1);
            if (sel == 0 && g_bios_mode)
                g_confirm = CONFIRM_HLE;    /* START: stop the BIOS, B: keep it */
            else
                g_bios_sel = sel;
        }
        return;
    }
    if (!(down & CONT_A))
        return;
    if (menu_needs_confirm(items[g_menu_sel]))
    {
        g_confirm = items[g_menu_sel];      /* START: yes, B: no */
        return;
    }
    menu_do(items[g_menu_sel]);
}

static void menu_do(int item)
{
    switch (item)
    {
    case MENU_SOUND:
        g_muted = !g_muted;
        break;
    case MENU_RESET:
        g_menu = 0;
        if (g_bios_mode)
        {
            start_bios();                   /* an empty VMU again */
            break;
        }
        save_stop(&g_vmu);                  /* writes what is not saved yet */
        start_program();                    /* loads it again, with its save */
        break;
    case MENU_STOP:
        g_menu = 0;
        stop_program();
        break;
    case MENU_COPY:
        {
            const vms_file *f = menu_copy_target();
            g_menu = 0;
            plan_copy(f);
            g_copy_screen = 1;
        }
        break;
    case MENU_RESUME:
    case MENU_RETURN:
        g_menu = 0;
        break;
    case MENU_RUNBIOS:
        g_menu = 0;
        run_bios();
        break;
    case CONFIRM_HLE:
        g_bios_sel = 0;
        g_menu = 0;
        printf("bios: built-in/HLE chosen, the Sega BIOS stops\n");
        stop_program();                     /* back to the file list; nothing was saved */
        break;
    case CONFIRM_MODE:
        g_menu = 0;
        g_mode_snap_us = 0;
        if (g_standalone)
        {
            printf("exit: the program ended\n");
            leave();
        }
        stop_program();
        break;
    case MENU_ABOUT:
        g_menu = 2;
        g_credits_top = 0;
        break;
    default:
        g_menu = 0;
        leave();
    }
}

static void credits_input(uint32_t down, int rows)
{
    if ((down & CONT_DPAD_UP) && g_credits_top > 0)
        g_credits_top--;
    if ((down & CONT_DPAD_DOWN) && g_credits_top + rows < g_ncredits)
        g_credits_top++;
    if (down & CONT_DPAD_LEFT)
        g_credits_top = g_credits_top > rows ? g_credits_top - rows : 0;
    if (down & CONT_DPAD_RIGHT)
        g_credits_top = g_credits_top + 2 * rows < g_ncredits ? g_credits_top + rows
                      : (g_ncredits > rows ? g_ncredits - rows : 0);
    if (down & (CONT_A | CONT_B | CONT_START))
        g_menu = 1;
}

/* Rows of the credits on screen, in each layout */
static int credits_rows(void)
{
    return g_panels ? (g_theme.credits.lines > 0 ? g_theme.credits.lines : 1) : 11;
}

static void panel_menu(void)
{
    static const help_item help[] = {
        { ICON_DPAD_UD, "Pad", "Select" }, { ICON_A, "A", "OK" }, { ICON_B, "B", "Back" },
        { ICON_DPAD_LR, "Left/Right", "Choose" } };
    const theme_box *l = &g_theme.list;
    int items[MENU_MAX], n = menu_items(items), i;
    int sel = items[g_menu_sel < n ? g_menu_sel : 0];
    /* items whose value changes with left/right: show it in the help bar */
    int choose = sel == MENU_SOUND || sel == MENU_FILTER || sel == MENU_VMU || (sel == MENU_BIOS && g_nbios);
    char hint[160];

    txt_box(&g_theme.title, 0, g_theme.text, g_playing ? "PotatoDC Menu - paused" : "PotatoDC Menu");
    if (g_confirm >= 0)
    {
        /* the question in a box ([popup] in THEME.INI); START: yes, B: no */
        static const help_item ask[] = { { ICON_START, "START", "Confirm" }, { ICON_B, "B", "Cancel" } };
        static const help_item ask_mode[] = { { ICON_START, "START", "Quit" }, { ICON_B, "B", "Keep playing" } };
        const theme_box *p = &g_theme.popup_text;
        char q[160], lines[6][LINE_BUF];
        int k, m;
        confirm_question(g_confirm, q, sizeof q);
        m = wrap(q, p->cols, lines, p->lines < 6 ? p->lines : 6);
        g_popup_x = g_theme.popup_x; g_popup_y = g_theme.popup_y;
        g_popup_w = g_theme.popup_w; g_popup_h = g_theme.popup_h;
        for (k = 0; k < m; k++)
            txt_box(p, k, g_theme.popup_fg ? g_theme.popup_fg : g_theme.text, lines[k]);
        help_bar(g_confirm == CONFIRM_MODE ? ask_mode : ask, 2);
        return;
    }
    for (i = 0; i < n; i++)
    {
        if (i == g_menu_sel)
            g_bar_y = l->y + i * l->row_h;
        if (i == g_menu_sel && (int)strlen(menu_label(items[i])) > l->cols)   /* scrolls */
        {
            char win[LINE_BUF];
            snprintf(win, sizeof win, "%.*s", l->cols < COLS_MAX ? l->cols : COLS_MAX, menu_label(items[i]) + g_scroll_off);
            txt_box(l, i, g_theme.highlight, win);
        }
        else
            txt_box(l, i, i == g_menu_sel ? g_theme.highlight : g_theme.text, menu_label(items[i]));
    }
    menu_hint(items[g_menu_sel < n ? g_menu_sel : 0], hint, sizeof hint);
    panel_description(hint, g_theme.desc.lines);
    panel_sound_exit(&g_theme.info, 1);
    help_bar(help, choose ? 4 : 3);
}

static void panel_credits(void)
{
    char ver[32];
    static const help_item help[] = { { ICON_DPAD_UD, "Pad", "Scroll" }, { ICON_B, "B", "Back" } };
    const theme_box *l = &g_theme.credits;
    int i, rows = credits_rows();

    build_credits(l->cols);
    if (g_theme.credits_title)
        txt_box(&g_theme.title, 0, g_theme.text, "About");
    for (i = 0; i < rows && g_credits_top + i < g_ncredits; i++)
        txt_box(l, i, i == 0 && g_credits_top == 0 && !credits_version_fixed() ? g_theme.highlight : g_theme.text,
                g_credit_lines[g_credits_top + i]);
    if (g_theme.credits_arrows_x >= 0)
    {
        if (g_credits_top > 0)
            icon_at(ICON_UP, g_theme.credits_arrows_x, g_theme.credits_arrow_up_y, 32);
        if (g_credits_top + rows < g_ncredits)
            icon_at(ICON_DOWN, g_theme.credits_arrows_x, g_theme.credits_arrow_down_y, 32);
    }
    if (credits_version_fixed())            /* [about] version_x / version_y */
    {
        snprintf(ver, sizeof ver, "PotatoDC %s", potato_version());
        txt_argb(g_theme.credits_ver_x, g_theme.credits_ver_y, g_theme.credits_ver_size, g_theme.highlight, ver);
    }
    if (about_status_fixed())               /* [about_status]: standalone, exit routine */
    {
        char s[ABOUT_STATUS_MAX][LINE_BUF];
        int k, n = about_status(s);
        for (k = 0; k < n && k < g_theme.about_status.lines; k++)
            txt_box(&g_theme.about_status, k, g_theme.text, s[k]);
    }
    if (g_theme.credits_help)
        help_bar(help, 2);
}

/* Plain layout (no theme) */
static void draw_menu_text(void)
{
    int items[MENU_MAX], n = menu_items(items), i;
    char hint[160], line[LINE_BUF];
    txt_clear();
    txt_line(0, WHITE, g_playing ? "PotatoDC Menu - paused" : "PotatoDC Menu");
    if (g_confirm >= 0)
    {
        char lines[4][LINE_BUF];
        int k, m;
        confirm_question(g_confirm, hint, sizeof hint);
        m = wrap(hint, 40, lines, 4);
        for (k = 0; k < m; k++)
            txt_line(LIST_ROW + 2 + k, WHITE, lines[k]);
        txt_line(15, GREY, g_confirm == CONFIRM_MODE ? "START: quit  B: keep playing" : "START: confirm  B: cancel");
        txt_upload();
        return;
    }
    for (i = 0; i < n; i++)
    {
        snprintf(line, sizeof line, "%c %s", i == g_menu_sel ? '>' : ' ', menu_label(items[i]));
        txt_line(LIST_ROW + i, i == g_menu_sel ? YELLOW : WHITE, line);
    }
    menu_hint(items[g_menu_sel < n ? g_menu_sel : 0], hint, sizeof hint);
    {
        char lines[2][LINE_BUF];
        int k, m = wrap(hint, 40, lines, 2);
        for (k = 0; k < m; k++)
            txt_line(12 + k, LIGHT, lines[k]);
    }
    {
        int sel = items[g_menu_sel < n ? g_menu_sel : 0];
        txt_line(15, GREY, sel == MENU_SOUND || sel == MENU_FILTER || sel == MENU_VMU || (sel == MENU_BIOS && g_nbios)
                 ? "Up/Down: select  A: OK  B: back  Left/Right: choose" : "D-pad: select  A: OK  B: back");
    }
    txt_upload();
}

static void draw_credits_text(void)
{
    int i;
    build_credits(40);
    txt_clear();
    txt_line(0, WHITE, "About");
    for (i = 0; i < 11 && g_credits_top + i < g_ncredits; i++)
        txt_line(2 + i, i == 0 && g_credits_top == 0 ? YELLOW : LIGHT, g_credit_lines[g_credits_top + i]);
    txt_line(15, GREY, "D-pad: scroll  B: back");
    txt_upload();
}

/* The notice, centred near the bottom, over any screen (theme layout) */
static void panel_notice(void)
{
    int size = g_theme.font_size;
    if (!notice_active())
        return;
    g_notice_w = (int)strlen(g_notice) * size + 24;
    g_notice_h = size + 16;
    g_notice_x = (SCREEN_W - g_notice_w) / 2;
    g_notice_y = 376;
    txt_argb(g_notice_x + 12, g_notice_y + 8, size, g_theme.popup_fg ? g_theme.popup_fg : g_theme.text, g_notice);
}

static void redraw(void)
{
    if (g_panels)
    {
        txt_clear();
        if (g_copy_screen)    panel_copy();
        else if (g_menu == 2) panel_credits();
        else if (g_menu)      panel_menu();
        else if (g_playing)   panel_play();
        else                  panel_browser();
        panel_notice();
        txt_upload();
        return;
    }
    if (g_copy_screen)    draw_copy_text();
    else if (g_menu == 2) draw_credits_text();
    else if (g_menu)      draw_menu_text();
    else if (g_playing)   draw_play_text();
    else                  draw_browser_text();
}

/* The Dreamcast's clock for the emulated VMU (year, month, day, hour, minute,
   second): 2000-01-01 00:00 if it was never set */
static void dc_clock(int t[6])
{
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    if (tm && tm->tm_year + 1900 >= 2000)
    {
        t[0] = tm->tm_year + 1900; t[1] = tm->tm_mon + 1; t[2] = tm->tm_mday;
        t[3] = tm->tm_hour; t[4] = tm->tm_min; t[5] = tm->tm_sec;
    }
    else
    {
        t[0] = 2000; t[1] = 1; t[2] = 1;
        t[3] = t[4] = t[5] = 0;
    }
}

static int start_program(void)
{
    int t[6];
    long n;
    g_bios_mode = 0;
    free(g_vms_data);
    n = load_program(g_cur.path, &g_vms_data, NULL);
    if (n < 0)
    {
        printf("cannot start %s\n", g_cur.path);
        return -1;
    }
    g_bios_run = g_bios_sel;                           /* menu: BIOS */
    g_vmu.rom = g_bios_run ? g_bioses[g_bios_run - 1].data : NULL;
    if (vmue_load_game(&g_vmu, g_vms_data, (vmue_u32)n) != 0)
    {
        printf("cannot start %s\n", g_cur.path);
        return -1;
    }
    dc_clock(t);
    vmue_set_date(&g_vmu, t[0], t[1], t[2], t[3], t[4], t[5]);
    save_start(&g_vmu, g_vms_data, (uint32_t)n, g_cur.desc);   /* applies its save, if a VMU has one */
    memset(g_level, 0, sizeof g_level);
    memset(g_sent_ok, 0, sizeof g_sent_ok);
    g_playing = 1;
    printf("playing %s (%s)\n", g_cur.path, g_cur.desc);
    return 0;
}

/*
 * Menu Run BIOS (normal mode, a Sega BIOS chosen): the BIOS starts from
 * reset on the selected (or playing) .VMU image, else on an empty, formatted
 * VMU, as a real VMU with a new battery: date setting, then its menus. Games
 * started from its Game mode go back to it. Nothing is saved to a real VMU.
 */
/* The .VMU image Run BIOS would use now: the file selected, or the one
   playing; NULL for an empty VMU */
static const vms_file *bios_image_target(void)
{
    const vms_file *f = g_playing ? (g_bios_mode ? NULL : &g_cur) : selected_file();
    return f && ends_with(f->path, ".vmu") ? f : NULL;
}

static int start_bios(void)
{
    int t[6];
    const char *name;
    int image = 0;
    if (g_bios_sel < 1 || g_bios_sel > g_nbios)
        return -1;
    g_bios_run = g_bios_sel;
    g_vmu.rom = g_bioses[g_bios_run - 1].data;
    if (g_bios_image[0])
    {
        uint8_t *data;
        long n = load_file(g_bios_image, &data);
        if (n == VMUE_FLASH_SIZE && data[VMUE_ROOT_BLOCK * VMUE_BLOCK_SIZE] == VMUE_FORMATTED)
        {
            memcpy(g_vmu.flash, data, VMUE_FLASH_SIZE);
            image = 1;
        }
        else
            printf("bios: %s is not a VMU image, empty VMU instead\n", g_bios_image);
        free(data);
    }
    if (!image)
    {
        g_bios_image[0] = 0;
        dc_clock(t);
        vmue_format_flash(&g_vmu, t[0], t[1], t[2], t[3], t[4], t[5]);
    }
    if (vmue_boot_bios(&g_vmu) != 0)
        return -1;
    memset(&g_cur, 0, sizeof g_cur);
    name = strrchr(g_bios_image, '/');
    if (image)
        snprintf(g_cur.desc, sizeof g_cur.desc, "VMU BIOS: %.53s", name ? name + 1 : g_bios_image);   /* fits desc */
    else
        snprintf(g_cur.desc, sizeof g_cur.desc, "Sega VMU BIOS %s",
                 g_bioses[g_bios_run - 1].ver[0] ? g_bioses[g_bios_run - 1].ver : bios_file(g_bios_run - 1));
    memset(g_level, 0, sizeof g_level);
    memset(g_sent_ok, 0, sizeof g_sent_ok);
    g_bios_mode = 1;
    g_playing = 1;
    printf("running the BIOS from %s\n", g_bioses[g_bios_run - 1].from);
    return 0;
}

/*
 * Theme layout when the theme has both MAIN and FONT, classic otherwise.
 * The VMU screen keeps its 3:2 ratio (one scale for both directions); as a
 * fail-safe it is shrunk if it would not fit the 640x480 screen, and moved
 * back on screen.
 */
static void apply_layout(void)
{
    float s, w, h;
    int x, y, b;

    g_panels = theme_has_background() && theme_has_font();
    if (g_panels)
    {
        s = g_theme.lcd_scale;
        x = g_theme.lcd_x;
        y = g_theme.lcd_y;
        b = g_theme.lcd_bezel;
        g_list_rows = g_theme.list.lines;
        g_bezel_argb = g_theme.bezel;
    }
    else
    {
        s = 8; x = -1; y = 64; b = 16;           /* screen + icons end at y 354 */
        g_list_rows = 10;
        g_bezel_argb = THEME_BEZEL_DEFAULT;
    }
    /* status icons strip under the screen (THEME.INI [icons]; always in the
       classic layout) */
    g_strip = (!g_panels || g_theme.icons_show) && g_theme.icons_size > 0
            ? g_theme.icons_gap + g_theme.icons_size : 0;
    g_icons_state = -1;
    if (b < 0) b = 0;
    if (s < 1) s = 1;
    w = VMUE_LCD_W * s + 2 * b;
    h = VMUE_LCD_H * s + g_strip + 2 * b;
    if (w > SCREEN_W || h > SCREEN_H)
    {
        float k = ((float)SCREEN_W - 2 * b) / VMUE_LCD_W, k2 = ((float)SCREEN_H - 2 * b - g_strip) / VMUE_LCD_H;
        s = k < k2 ? k : k2;
        w = VMUE_LCD_W * s + 2 * b;
        h = VMUE_LCD_H * s + g_strip + 2 * b;
        printf("theme: VMU screen too big, scale reduced to %.2f\n", (double)s);
    }
    if (x < 0) x = (int)((SCREEN_W - (w - 2 * b)) / 2);          /* x = center */
    if (x - b < 0) x = b;
    if (x + w - b > SCREEN_W) x = (int)(SCREEN_W - w + b);
    if (y - b < 0) y = b;
    if (y + h - b > SCREEN_H) y = (int)(SCREEN_H - h + b);
    g_lcd_scale = s;
    g_lcd_x = x;
    g_lcd_y = y;
    g_bezel = b;
}

/*
 * Splash screen (not in a build with GinBoot: its menu disc has its own):
 * the theme's SPLASH image, or a text title on the background, faded in from
 * black and out again. Any button skips to the fade-out.
 */
#define SPLASH_FADE_MS  350
#define SPLASH_HOLD_MS  2300                /* 3 s in all with the two fades */

static uint32_t read_pads(void);

/* The splash screen's text: the version always ([version] in THEME.INI),
   the title too when the theme has no SPLASH image */
/* "v1.000 (...)" on the splash screen: [colors] version, else text */
#define VERSION_COLOR (g_theme.version_color ? g_theme.version_color : g_theme.text)

static void splash_text(int image)
{
    static const char *const lines[] = { "VMU Emulator", "A DreamPotato rewrite", "for the Sega Dreamcast" };
    int i;
    txt_clear();
    if (image)
    {
        if (theme_has_font() && g_theme.version.lines > 0)
            txt_argb(g_theme.version.x, g_theme.version.y, g_theme.version.size, VERSION_COLOR, potato_version());
    }
    else if (theme_has_font())
    {
        txt_argb((SCREEN_W - 8 * 32) / 2, 128, 32, g_theme.text, "PotatoDC");
        for (i = 0; i < 3; i++)
            txt_argb((SCREEN_W - (int)strlen(lines[i]) * 16) / 2, 180 + i * 24, 16, i ? g_theme.light : g_theme.highlight, lines[i]);
        if (g_theme.version.lines > 0)
            txt_argb(g_theme.version.x, g_theme.version.y, g_theme.version.size, VERSION_COLOR, potato_version());
    }
    else
    {
        txt_at((SCREEN_W - 8 * 12) / 2, 168, 12, WHITE, "PotatoDC");
        for (i = 0; i < 3; i++)
            txt_at((SCREEN_W - (int)strlen(lines[i]) * 12) / 2, 216 + i * 24, 12, i ? LIGHT : YELLOW, lines[i]);
        txt_at((SCREEN_W - (int)strlen(potato_version()) * 12) / 2, 312, 12, VERSION_GREY, potato_version());
    }
    txt_upload();
}

static void run_splash(void)
{
    const int total = 2 * SPLASH_FADE_MS + SPLASH_HOLD_MS;
    uint64_t t0 = timer_ms_gettime64();
    uint32_t prev = read_pads();
    int image = theme_has_splash();

    splash_text(image);
    icon_to_real_vmus(1);
    for (;;)
    {
        int t = (int)(timer_ms_gettime64() - t0), a;
        uint32_t btn = read_pads();
        if ((btn & ~prev) && t < SPLASH_FADE_MS + SPLASH_HOLD_MS)
        {
            t0 = timer_ms_gettime64() - (SPLASH_FADE_MS + SPLASH_HOLD_MS);   /* skip to the fade-out */
            t = SPLASH_FADE_MS + SPLASH_HOLD_MS;
        }
        prev = btn;
        if (t >= total)
            break;
        a = t < SPLASH_FADE_MS ? t * 255 / SPLASH_FADE_MS
          : t < SPLASH_FADE_MS + SPLASH_HOLD_MS ? 255
          : (total - t) * 255 / SPLASH_FADE_MS;

        if (g_stream != SND_STREAM_INVALID)
            snd_stream_poll(g_stream);
        pvr_wait_ready();
        pvr_scene_begin();
        pvr_list_begin(PVR_LIST_OP_POLY);
        if (!theme_draw_splash(1.0f) && !theme_draw_background(BG_MENU, 1.0f))
            quad(0, 0, 0, PVR_LIST_OP_POLY, 0, 0, SCREEN_W, SCREEN_H, 0, 0, PLAIN_BG_ARGB, 1.0f);
        pvr_list_finish();
        pvr_list_begin(PVR_LIST_TR_POLY);
        draw_text_layer();
        /* fade: black on top, transparent when a = 255 */
        quad(0, 0, 0, PVR_LIST_TR_POLY, 0, 0, SCREEN_W, SCREEN_H, 0, 0, (uint32_t)(255 - a) << 24, 9.0f);
        pvr_list_finish();
        pvr_scene_finish();
    }
    pvr_wait_ready();                       /* the last frame is drawn: the texture is free */
    theme_free_splash();
}

static void leave(void)
{
    uint64_t t0;
    if (g_playing)
        save_stop(&g_vmu);
    settings_store();                       /* changed in the menu just before Exit */
    for (t0 = timer_ms_gettime64(); g_vbeep_port >= 0 && timer_ms_gettime64() - t0 < BEEP_WAIT_MS; )
    {
        vmu_beep_poll();                    /* let that beep finish */
        thd_sleep(10);
    }
    clear_real_vmus();
    if (g_vbeep_port >= 0 && g_vbeep_on)    /* never leave a VMU beeping */
    {
        maple_device_t *dev = maple_enum_dev(g_vbeep_port, g_vbeep_unit);
        if (dev)
            vmu_beep_raw(dev, 0);
    }
    if (g_stream != SND_STREAM_INVALID)
    {
        snd_stream_stop(g_stream);
        snd_stream_destroy(g_stream);
    }
    snd_stream_shutdown();
    potato_exit();
}

static uint8_t map_buttons(uint32_t b)
{
    uint8_t m = 0;
    if (b & CONT_DPAD_UP)    m |= VMUE_BTN_UP;
    if (b & CONT_DPAD_DOWN)  m |= VMUE_BTN_DOWN;
    if (b & CONT_DPAD_LEFT)  m |= VMUE_BTN_LEFT;
    if (b & CONT_DPAD_RIGHT) m |= VMUE_BTN_RIGHT;
    if (b & CONT_A)          m |= VMUE_BTN_A;
    if (b & CONT_B)          m |= VMUE_BTN_B;
    if (b & CONT_X)          m |= VMUE_BTN_SLEEP;
    if (b & CONT_Y)          m |= VMUE_BTN_MODE;
    return m;
}

/* Every controller plays: buttons are combined, and the analogue stick
   works as the D-pad. The triggers are not used. */
static uint32_t read_pads(void)
{
    uint32_t btn = 0;
    int i;
    for (i = 0; i < 4; i++)
    {
        maple_device_t *cont = maple_enum_dev(i, 0);
        cont_state_t *st;
        if (!cont || !(cont->info.functions & MAPLE_FUNC_CONTROLLER))
            continue;
        st = (cont_state_t *)maple_dev_status(cont);
        if (!st)
            continue;
        btn |= st->buttons;
        if (st->joyx < -STICK_DEADZONE) btn |= CONT_DPAD_LEFT;
        if (st->joyx > STICK_DEADZONE) btn |= CONT_DPAD_RIGHT;
        if (st->joyy < -STICK_DEADZONE) btn |= CONT_DPAD_UP;
        if (st->joyy > STICK_DEADZONE) btn |= CONT_DPAD_DOWN;
    }
    return btn;
}

/* Back to the file list (normal mode) */
static void stop_program(void)
{
    save_stop(&g_vmu);                  /* writes what is not saved yet */
    g_playing = 0;
    g_bios_mode = 0;
    icon_to_real_vmus(1);               /* the program's last screen goes */
    selected_file();
}

/*
 * CD lid (normal mode). The drive status is read 4 times a second, even while
 * a program plays (it runs from RAM and goes on); the file list follows once
 * it is on screen again. Lid opened (or no disc): the list leaves /cd for the
 * device list, where /cd is then missing. Lid closed with a disc in, or the
 * disc changed while playing: back into /cd (its ROMS folder), read anew.
 * A GDEMU or other drive emulator never reports an open lid: nothing changes.
 */
static int g_cd_open;       /* the lid is open / no disc now */
static int g_cd_opened;     /* times the lid opened (counter) */
static int g_cd_seen;       /* g_cd_opened as the list last followed it */
static int g_cd_shown_open; /* the list shows the lid open */
static int g_cd_back;       /* the list left /cd for the lid: go back on close */

static void cd_lid_poll(void)
{
    static uint64_t next;
    uint64_t t = timer_ms_gettime64();
    int status, type, open;
    if (t < next)
        return;
    next = t + 250;
    if (cdrom_get_status(&status, &type) < 0)
        return;                             /* busy: next time */
    open = status == CD_STATUS_OPEN || status == CD_STATUS_NO_DISC;
    if (open != g_cd_open)
    {
        g_cd_open = open;
        if (open)
            g_cd_opened++;
        printf("cd: %s (status %d)\n", open ? "lid open / no disc" : "disc in", status);
    }
}

static int in_cd(void)
{
    return !strncmp(g_cwd, "/cd", 3) && (g_cwd[3] == 0 || g_cwd[3] == '/');
}

/* The file list is on screen: follow the lid (returns 1 if the list changed) */
static int cd_lid_follow(void)
{
    if (g_cd_open && !g_cd_shown_open)
    {
        g_cd_shown_open = 1;
        g_cd_seen = g_cd_opened;
        if (in_cd())
            g_cd_back = 1;
        if (in_cd() || !g_cwd[0])
        {
            g_cwd[0] = 0;
            read_dir();                     /* the device list, without /cd */
            notice("Disc removed");
            return 1;
        }
    }
    else if (!g_cd_open && (g_cd_shown_open || g_cd_seen != g_cd_opened))
    {
        /* the lid closed, or opened and closed while the list was not shown */
        int back = g_cd_back || in_cd();
        g_cd_shown_open = 0;
        g_cd_seen = g_cd_opened;
        g_cd_back = 0;
        if (back)
        {
            snprintf(g_cwd, sizeof g_cwd, "/cd");
            enter_roms_folder();
            if (read_dir() < 0)
            {
                g_cwd[0] = 0;               /* not readable (yet): the devices */
                read_dir();
            }
        }
        else if (!g_cwd[0])
            read_dir();                     /* /cd shows again */
        else
            return 0;
        return 1;
    }
    return 0;
}

static void browser_input(uint32_t down)
{
    if (g_nent > 0)
    {
        if ((down & CONT_DPAD_UP) && g_sel > 0)            g_sel--;
        if ((down & CONT_DPAD_DOWN) && g_sel < g_nent - 1) g_sel++;
        if ((down & CONT_DPAD_LEFT))  g_sel = g_sel > LIST_ROWS ? g_sel - LIST_ROWS : 0;
        if ((down & CONT_DPAD_RIGHT)) g_sel = g_sel + LIST_ROWS < g_nent ? g_sel + LIST_ROWS : g_nent - 1;
        if (g_sel < g_top) g_top = g_sel;
        if (g_sel >= g_top + LIST_ROWS) g_top = g_sel - LIST_ROWS + 1;
    }
    if ((down & CONT_A) && g_nent > 0)
    {
        if (open_entry(g_sel))
            start_program();
    }
    else if ((down & CONT_B) && g_cwd[0])
        go_up();
    else if ((down & CONT_Y) && can_run_bios())
        run_bios();                         /* as the menu's Run BIOS */
    else if (down & CONT_START)
        open_menu();
}

int main(int argc, char **argv)
{
    uint32_t prev = 0;
    uint64_t last_us, rem = 0;
    (void)argc; (void)argv;

    printf("PotatoDC - VMU Emulator %s\n", potato_version());   /* first: before any other log */
#ifdef DEBUG
    gdb_init();                             /* make DEBUG=1: waits here for GDB (dcload, or serial at 57600) */
#endif
    pvr_init_defaults();
    fix_sound_driver();
    snd_stream_init();

    g_lcd_tex = pvr_mem_malloc(sizeof g_lcd_pix);
    g_txt_tex = pvr_mem_malloc(TXT_W * TXT_H * 2);
    g_txt_pix = (uint16_t *)memalign(CACHE_LINE, TXT_W * TXT_H * sizeof *g_txt_pix);
    theme_load();
    apply_layout();

    vmue_init(&g_vmu, NULL);
    vmue_audio_config(&g_vmu, AUDIO_RATE, 9000);

    g_stream = snd_stream_alloc(audio_cb, AUDIO_BUF_BYTES);
    if (g_stream != SND_STREAM_INVALID)
        snd_stream_start(g_stream, AUDIO_RATE, 0);

    g_standalone = find_embedded(&g_cur) || find_external(&g_cur);
    if (g_standalone)
    {
        load_bios(0);                       /* romdisk only: never touch the disc */
#ifdef HAVE_GINBOOT
        theme_free_splash();                /* a compilation disc's program: no splash, the
                                               menu disc has its own, shown on the way back */
#else
        run_splash();                       /* a single-program disc: PotatoDC's splash first */
#endif
        settings_load();                    /* POTATODC.SYS on a VMU: after the splash, so its notice shows */
        printf("standalone: %s, exit to %s\n", g_cur.path, exit_target_name());
        if (start_program() != 0)
            leave();
    }
    else
    {
        storage_mount();
        theme_load_external();              /* THEME folder on /sd, /cd, /pc */
        apply_layout();
        run_splash();
        load_bios(1);
        settings_load();                    /* POTATODC.SYS on a VMU: after the splash, so its notice shows */
        read_dir();
    }
    redraw();
    last_us = timer_us_gettime64();

    for (;;)
    {
        uint32_t btn = read_pads(), down;
        uint64_t now;
        int was_playing = g_playing, was_copy = g_copy_screen, was_muted = g_muted, was_sel = g_sel;
        int was_menu = g_menu, was_menu_sel = g_menu_sel;
        const dir_entry *was_ent = g_ent;

        down = btn & ~prev;
        prev = btn;
        now = timer_us_gettime64();
        if (!g_standalone)
            cd_lid_poll();

        {
            /* Up/down held in the list and the menus repeat, faster and faster */
            static int up_held, up_rep, dn_held, dn_rep;
            int up = key_repeat((btn & CONT_DPAD_UP) != 0, &up_held, &up_rep);
            int dn = key_repeat((btn & CONT_DPAD_DOWN) != 0, &dn_held, &dn_rep);
            if (!g_playing || g_menu)
            {
                down &= ~(uint32_t)(CONT_DPAD_UP | CONT_DPAD_DOWN);
                if (up) down |= CONT_DPAD_UP;
                if (dn) down |= CONT_DPAD_DOWN;
            }
        }

#ifdef AUTOCOPY
        /* make AUTOCOPY=1 (standalone): copy after 3 s, answering A;
           AUTOCOPY=2: only open the copy screen (nothing is written) */
        {
            static int frames = 0;
            frames++;
            if (frames == 180) { plan_copy(&g_cur); g_copy_screen = 1; }
#if AUTOCOPY != 2
            if (frames == 270) down |= g_copy.ok ? CONT_A : CONT_B;
            if (frames == 400) down |= CONT_B;
#endif
        }
#endif
#ifdef AUTOOPEN
        /* make AUTOOPEN=1 (normal mode, test): A on /cd, then on the first file */
        {
            static int frames = 0;
            frames++;
            if (!g_playing && (frames == 120 || frames == 180))
            {
                if (frames == 180)
                    while (g_sel < g_nent - 1 && g_ent[g_sel].dir) g_sel++;
                down |= CONT_A;
            }
        }
#endif
#ifdef AUTOMENU
        /* make AUTOMENU=1 (test): START after 5 s, then the VMU item and A (VMU: next) */
        {
            static int frames = 0;
            frames++;
            if (frames == 300) down |= CONT_START;
            if (frames == 360 && g_menu == 1)
            {
                int it[MENU_MAX], k, n = menu_items(it);
                for (k = 0; k < n; k++)
                    if (it[k] == MENU_VMU)
                        g_menu_sel = k;
                down |= CONT_X;             /* unused in the menu: just a redraw */
            }
            if (frames == 480) down |= CONT_A;
        }
#endif
#ifdef AUTOEXIT
        /* make AUTOEXIT=n: leave after n seconds (tests the exit path) */
        {
            static uint64_t t0;
            if (!t0) t0 = now;
            if (now - t0 > (uint64_t)AUTOEXIT * 1000000u)
            {
                printf("autoexit after %u ms\n", (unsigned)((now - t0) / 1000));
                leave();
            }
        }
#endif

        if (g_copy_screen)
        {
            if (g_copy_screen == 1 && g_copy.ok && (down & CONT_A))
            {
                do_copy();
                g_copy_screen = 2;
                printf("copy %s: %s / %s / %s\n", g_copy.fname, g_copy.line[1], g_copy.line[2], g_copy.line[3]);
            }
            else if (down & CONT_B)
            {
                if (g_copy_screen == 1)
                    printf("copy %s refused/cancelled: %s / %s / %s\n", g_copy.fname,
                           g_copy.line[1], g_copy.line[2], g_copy.line[3]);
                g_copy_screen = 0;
                copy_free();
            }
        }
        else if (g_menu == 2)
            credits_input(down, credits_rows());
        else if (g_menu)
            menu_input(down);
        else if (!g_playing)
        {
            if (cd_lid_follow())
                was_menu = -1;                  /* the list changed: redraw */
            browser_input(down);
        }
        else
        {
            uint64_t dt = now - last_us, q;
            if (dt > STALL_MAX_US) dt = STALL_MAX_US;
            q = dt * VMUE_QUARTZ_HZ + rem;     /* quartz ticks, in millionths */
            rem = q % US_PER_S;
#ifdef AUTOPLAY
            /* make AUTOPLAY=1 (test): test/vmubatch.c's input, A every 3 s and a
               D-pad direction in between, from 2 s after the program started */
            {
                static const uint32_t pad[4] = { CONT_DPAD_UP, CONT_DPAD_DOWN, CONT_DPAD_LEFT, CONT_DPAD_RIGHT };
                static int f = 0;
                enum { START = 120, PERIOD = 180, PRESS = 12, DPAD = 90 };   /* frames: 2 s, 3 s, 0.2 s, 1.5 s */
                int t = ++f % PERIOD;
                if (f >= START)
                {
                    if (t < PRESS) btn |= CONT_A;
                    else if (t >= DPAD && t < DPAD + PRESS) btn |= pad[(f / PERIOD) & 3];
                }
            }
#endif
            if ((down & CONT_Y) && !g_bios_mode)
            {
                g_mode_snap = g_vmu;            /* before the program sees MODE */
                g_mode_snap_us = now;
            }
            vmue_set_buttons(&g_vmu, map_buttons(btn));
            vmue_run(&g_vmu, (vmue_u32)(q / US_PER_S));
            save_poll(&g_vmu, g_copy_screen);   /* 2 s after the game's last flash write */

            if (down & CONT_START)
                open_menu();                    /* the program pauses meanwhile */
            else if (g_vmu.status != VMUE_RUNNING)
            {
                if (g_vmu.status == VMUE_BAD_BIOS_CALL)
                    printf("stopped: call to unknown BIOS address %04X\n", g_vmu.bad_call_pc);
                if (g_vmu.status == VMUE_EXITED && g_mode_snap_us && now - g_mode_snap_us < MODE_GRACE_US)
                {
                    open_menu();                /* MODE just now: ask (START: quit, B: go on) */
                    g_confirm = CONFIRM_MODE;
                }
                else
                {
                    if (g_standalone)
                    {
                        printf("exit: the program ended\n");
                        leave();
                    }
                    stop_program();
                }
            }
        }
        last_us = now;

        {
            static char shown[40];
            if (g_playing && strcmp(shown, save_status()))
            {
                snprintf(shown, sizeof shown, "%s", save_status());
                was_playing = -1;                   /* force a redraw */
            }
        }
        {
            /* the selected file name scrolls when too long for the list */
            int scrolled = 0;
            if (g_sel != was_sel || g_ent != was_ent || g_menu != was_menu || g_playing != was_playing
                || g_menu_sel != was_menu_sel || (g_menu == 1 && down))
                scroll_reset();
            else if (g_panels && g_menu == 1 && !g_copy_screen)
            {
                int items[MENU_MAX], n = menu_items(items);
                if (g_menu_sel < n)
                    scrolled = scroll_step((int)strlen(menu_label(items[g_menu_sel])),
                                           g_theme.list.cols < COLS_MAX ? g_theme.list.cols : COLS_MAX);
            }
            else if (g_panels && !g_playing && !g_menu && !g_copy_screen && g_nent > 0)
                scrolled = scroll_step((int)strlen(g_ent[g_sel].name)
                                       + (g_ent[g_sel].dir && strcmp(g_ent[g_sel].name, "..") && g_cwd[0]),
                                       g_theme.list.cols < COLS_MAX ? g_theme.list.cols : COLS_MAX);
            if (scrolled)
                was_playing = -1;                   /* force a redraw */
        }
        if (was_menu == 1 && !g_menu)
            settings_store();                   /* the menu closed: keep what changed */
        {
            static int notice_shown;            /* the notice appears, then goes */
            int shown = notice_active();
            if (shown != notice_shown)
            {
                notice_shown = shown;
                was_menu = -1;                  /* force a redraw */
            }
        }
        if (g_playing != was_playing || g_copy_screen != was_copy || g_muted != was_muted
            || g_sel != was_sel || g_ent != was_ent || g_menu != was_menu
            || ((!g_playing || g_menu) && down))
            redraw();

        render_frame();
    }
    return 0;
}
