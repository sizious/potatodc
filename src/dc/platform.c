/*
 * platform.c - PotatoDC storage and exit paths (KallistiOS).
 *
 * Storage (normal mode): /cd is always there, /pc when dcload is attached;
 * an SD card adapter (serial port) is mounted on /sd and, in builds made
 * with IDE=1, a G1 ATA (IDE) device on /ide; first FAT partition of each.
 *
 * Exit, in this order:
 *   - the exit program (GinBoot on a Ginsu disc, which gets its menu back
 *     without the BIOS): read from the file the build names (make
 *     EXITPROGRAM=...), else from the disc when a Ginsu menu started
 *     PotatoDC, else the copy the build embeds (make EXITPROGRAM_EMBED=...),
 *   - dcload, when PotatoDC was started from dcload-ip / dcload-serial,
 *   - the BIOS menu otherwise.
 */
#include <kos.h>
#include <arch/arch.h>
#include <dc/fs_dcload.h>
#include <dc/sd.h>
#include <dc/g1ata.h>
#include <fat/fs_fat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "../bincheck/bincheck.h"
#include "../bincheck/scramble.h"

static int g_sd_mounted, g_ide_mounted;

void storage_mount(void)
{
    static kos_blockdev_t sd_dev;
#ifdef WITH_IDE
    static kos_blockdev_t ide_dev;
#endif
    uint8_t type;

    fs_fat_init();

#ifndef NO_SD
    if (sd_init() == 0)
    {
        if (sd_blockdev_for_partition(0, &sd_dev, &type) == 0 &&
            fs_fat_mount("/sd", &sd_dev, FS_FAT_MOUNT_READONLY) == 0)
            g_sd_mounted = 1;
        else
            sd_shutdown();
    }
#endif

#ifdef WITH_IDE
    /* Off unless built with IDE=1: g1_ata_init() selects the IDE slave and
       sends IDENTIFY on the GD-ROM's bus, then waits for BSY with no timeout.
       Demul's GD-ROM never clears it (PotatoDC hung on a black screen), and
       a stock console has no slave anyway. */
    if (g1_ata_init() == 0)
    {
        if (g1_ata_blockdev_for_partition(0, 1, &ide_dev, &type) == 0 &&
            fs_fat_mount("/ide", &ide_dev, FS_FAT_MOUNT_READONLY) == 0)
            g_ide_mounted = 1;
        else
            g1_ata_shutdown();
    }
#endif
    printf("storage: sd %s, ide %s, dcload %s\n", g_sd_mounted ? "yes" : "no",
           g_ide_mounted ? "yes" : "no", dcload_type != DCLOAD_TYPE_NONE ? "yes" : "no");
}

static void storage_unmount(void)
{
    if (g_sd_mounted)  { fs_fat_unmount("/sd");  sd_shutdown();     g_sd_mounted = 0; }
    if (g_ide_mounted) { fs_fat_unmount("/ide"); g1_ata_shutdown(); g_ide_mounted = 0; }
}

int storage_has_dcload(void)
{
    return dcload_type != DCLOAD_TYPE_NONE;
}

/* ---------------------------------------------------------------------- */
/* CD read mode fix for GDEMU                                              */
/* ---------------------------------------------------------------------- */

/* KOS picks the data track read mode from the disc type reported by the
   drive: CD-ROM XA (Mode 2) only when the type is CD_CDROM_XA, Mode 1
   otherwise. GDEMU reports every image as a GD-ROM (0x80), so a MIL-CD data
   track (Mode 2) is read as Mode 1 and fs_iso9660 cannot find the volume
   descriptor ("No device found."). cdrom_reinit() is wrapped at link time
   (-Wl,--wrap=cdrom_reinit, also used by fs_iso9660): after the normal init,
   the volume descriptor is probed and the other read mode is tried when it
   cannot be read. Real CD-ROM drives report the right type and are left
   untouched. */

#ifndef CD_GDROM
#define CD_GDROM 0x80
#endif

int __real_cdrom_reinit(void);

/* 1 if the ISO 9660 volume descriptor of the data track can be read,
   0 if it cannot, -1 if there is no data track to probe. */
static int cd_probe_volume(void)
{
    static cd_toc_t toc;
    static uint8_t sector[2048] __attribute__((aligned(32)));
    uint32_t base;

    if (cdrom_read_toc(&toc, false) != ERR_OK)
        return -1;
    base = cdrom_locate_data_track(&toc);
    if (!base)
        return -1;
    if (cdrom_read_sectors_ex(sector, base + 16, 1, false) != ERR_OK)
        return 0;
    return memcmp(sector + 1, "CD001", 5) == 0;
}

int __wrap_cdrom_reinit(void)
{
    int status, type, r;

    r = __real_cdrom_reinit();
    if (r != ERR_OK)
        return r;
    if (cdrom_get_status(&status, &type) < 0 || type != CD_GDROM)
        return r;
    if (cd_probe_volume() != 0)
        return r;

    /* 2048 = CD-ROM XA (Mode 2 Form 1) data, 2048-byte sectors */
    r = cdrom_reinit_ex(CDROM_READ_DEFAULT, 2048, 2048);
    if (r == ERR_OK && cd_probe_volume() == 1) {
        printf("cd: GD-ROM type reported, Mode 2 data track, read mode switched\n");
        return r;
    }

    printf("cd: volume descriptor unreadable in both read modes\n");
    return __real_cdrom_reinit();
}

/* ---------------------------------------------------------------------- */
/* Ginsu launch context                                                    */
/* ---------------------------------------------------------------------- */
/*
 * When a Ginsu menu launcher starts a program, GINXFER.BIN parses the
 * loaded binary for a GINSU_COMMAND_XFER structure (Katana's ginsu.h: GCX_SIZE
 * bytes beginning with GCX_HEADER_ID, GCX_VERSION_ID, GCX_VERIFY_ID, GCX_SIZE) and
 * writes the launch context into it: command line arguments (Ginsu.Command, the
 * target executable path, e.g. "\VMU_001\PNA.BIN") and base path.
 * PotatoDC embeds an empty structure which remains zeroed unless populated by Ginsu.
 */
/* The names of Katana's ginsu.h */
#define GCX_HEADER_ID       0x47494E53u     /* 'GINS' (in memory "SNIG", little-endian) */
#define GCX_VERSION_ID      1
#define GCX_VERIFY_ID       0x3AC59E76u
#define GCX_SIZE            0x2000          /* gcx_Size: sizeof the whole block */
#define GCX_SIZE_SMALL_INFO 64
#define GCX_SIZE_LARGE_INFO 256
#define GCX_SIZE_RESERVED   (GCX_SIZE - 0x380)

typedef struct
{
    uint32_t header, version, verify, size;
    uint32_t load_addr, load_sectors, first_gdda, launch_via_xfer, exec_fn;
    uint32_t pad[7];
    char     run_default[GCX_SIZE_SMALL_INFO];  /* $040 */
    char     xfer_program[GCX_SIZE_SMALL_INFO]; /* $080 */
    char     base_path[GCX_SIZE_SMALL_INFO];    /* $0C0 */
    char     cmdline[GCX_SIZE_LARGE_INFO];      /* $100 */
    char     user_data[GCX_SIZE_LARGE_INFO];    /* $200 */
    char     corner_icon[GCX_SIZE_SMALL_INFO];  /* $300 */
    char     path_default[GCX_SIZE_SMALL_INFO]; /* $340 */
    char     reserved[GCX_SIZE_RESERVED];       /* $380 */
} ginsu_context;

/* GINXFER checks gcx_Size: the block must be exactly GCX_SIZE bytes */
typedef char ginsu_context_size_check[sizeof(ginsu_context) == GCX_SIZE ? 1 : -1];

volatile ginsu_context g_ginsu_context __attribute__((aligned(CACHE_LINE), used)) = {
    GCX_HEADER_ID, GCX_VERSION_ID, GCX_VERIFY_ID, GCX_SIZE
};

static int ginsu_started(void)
{
    /* (The header signature is omitted from comparison logic to prevent the
       literal value from appearing in the literal pool, which GINXFER could
       mistakenly identify as our context block) */
    return g_ginsu_context.version == GCX_VERSION_ID && g_ginsu_context.verify == GCX_VERIFY_ID
        && g_ginsu_context.size == GCX_SIZE && g_ginsu_context.cmdline[0];
}

/*
 * Argument `index` of the Ginsu command line (0 = the executable). Ginsu
 * passes it already parsed (Ginsu.pdf, 5.4 and 8.7, what gsGetArgV() walks):
 * each argument a string of its own, one after the other, an empty one at
 * the end; "\VMU\POTATODC.BIN NOICE.VMS" arrives as
 * "\VMU\POTATODC.BIN" 00 "NOICE.VMS" 00 00 (checked with GINXFER.BIN). In
 * GINSU.INI, a Ginsu.Command with arguments must be quoted, as INI values
 * stop at a space. Backslashes become slashes. 0 when there is no such one.
 */
int ginsu_arg(int index, char *out, size_t size)
{
    const volatile char *s = g_ginsu_context.cmdline, *end = s + sizeof g_ginsu_context.cmdline;
    int k;
    if (!ginsu_started() || size == 0)
        return 0;
    for (k = 0; s < end && *s; k++)
    {
        size_t n = 0;
        for (; s < end && *s; s++)
            if (k == index && n < size - 1)
                out[n++] = *s == '\\' ? '/' : *s;
        if (k == index)
        {
            out[n] = 0;
            return 1;
        }
        s++;                                /* past this argument's end */
    }
    return 0;
}

int ginsu_self_path(char *out, size_t size)
{
    char cmd[256];
    if (!ginsu_arg(0, cmd, sizeof cmd))
        return 0;
    snprintf(out, size, "/cd%s%.250s", cmd[0] == '/' ? "" : "/", cmd);
    printf("ginsu: started as %s (base path \"%s\")\n", out, (const char *)g_ginsu_context.base_path);
    return 1;
}

int ginsu_base_path(char *out, size_t size)
{
    char p[64];
    size_t i;
    if (!ginsu_started() || !g_ginsu_context.base_path[0])
        return 0;
    for (i = 0; i < sizeof p - 1 && g_ginsu_context.base_path[i]; i++)
        p[i] = g_ginsu_context.base_path[i] == '\\' ? '/' : g_ginsu_context.base_path[i];
    while (i > 1 && p[i - 1] == '/')
        i--;                                /* "\VMU\" -> "/VMU"; the root stays "/" */
    p[i] = 0;
    snprintf(out, size, "/cd%s%s", p[0] == '/' ? "" : "/", p[0] == '/' && !p[1] ? "" : p);
    return 1;
}

/* ---------------------------------------------------------------------- */
/* Exit program                                                            */
/* ---------------------------------------------------------------------- */
/*
 * The exit program is a Dreamcast binary that PotatoDC starts on exit, in
 * place of dcload or the BIOS; on a Ginsu disc it is GinBoot, the disc's
 * boot program, which brings the disc's menu back without the BIOS. Its
 * image comes from, in this order:
 *
 *   - a file, read at exit time:
 *       - the one the build names (make EXITPROGRAM=/cd/...), any KOS path:
 *         nothing is embedded;
 *       - else, when a Ginsu menu started PotatoDC, EXIT_GINSU_FILE: the
 *         very binary the disc boots from (GinBoot), already binhacked with
 *         the disc's MSINFO, accepted only if it holds a Ginsu context block.
 *         A single generic PotatoDC thus fits every Ginsu disc, and doesn't
 *         need a rebuild when the disc's layout changes.
 *     Either file is unscrambled when libbincheck finds it scrambled (a
 *     CD-R's 1ST_READ.BIN is);
 *   - the build (make EXITPROGRAM_EMBED=...), when the file can't be read or
 *     used. The copy is stored with all bits inverted (exitprog.o, created
 *     by the Makefile): GinBoot holds a Ginsu context block of 0x2000 bytes
 *     starting with "SNIG", and when the menu executes PotatoDC, GINXFER.BIN
 *     searches the loaded binary for such a block and overwrites it. Stored
 *     plain, it would be corrupted before PotatoDC even starts (see the exit
 *     loader documentation).
 *
 * Either way, the image is copied to PROGRAM_START and started by exitgo.s.
 */
#ifndef EXIT_GINSU_FILE
#define EXIT_GINSU_FILE "/cd/1ST_READ.BIN"
#endif

extern const uint32_t exitgo_start[], exitgo_end[];
/* build/exitprog_cfg.c, see the Makefile: "" when not set */
extern const char exit_program_path[];  /* make EXITPROGRAM=... */
extern const char exit_embed_name[];    /* file name of make EXITPROGRAM_EMBED=... */
#ifdef HAVE_EXIT_EMBED
extern const uint32_t exitprog_inv[], exitprog_inv_end[];
#endif

#define PROGRAM_START    0x8C010000u    /* where a Dreamcast program runs (PotatoDC, the exit program) */
#define GINBOOT_AREA_END 0x8C02C000u    /* GinBoot uses PROGRAM_START.. */
#define RAM_END          0x8D000000u
#define EXIT_MAX_SIZE    (RAM_END - PROGRAM_START)
void arch_shutdown(void);           /* kernel/arch/dreamcast/kernel/init.c */
#define P2(a) ((((uintptr_t)(a)) & 0x1FFFFFFFu) | 0xA0000000u)

/* The file the exit program is read from; NULL when there is none */
static const char *exit_file(void)
{
    if (exit_program_path[0])
        return exit_program_path;
    return ginsu_started() ? EXIT_GINSU_FILE : NULL;
}

int exit_has_program(void)
{
#ifdef HAVE_EXIT_EMBED
    return 1;
#else
    return exit_file() != NULL;
#endif
}

const char *exit_program_name(void)
{
    const char *path = exit_file(), *name;
    if (!path)
        return exit_embed_name;
    name = strrchr(path, '/');
    return name ? name + 1 : path;
}

/* What Exit goes back to, for the player (GinBoot starts the disc's menu) */
const char *exit_target_name(void)
{
    if (exit_has_program())
        return "the main program";
    return storage_has_dcload() ? "dcload" : "the Dreamcast menu";
}

/* The end of the area an exit program of `bytes` bytes is copied to */
static uintptr_t exit_area_end(size_t bytes)
{
    uintptr_t end = PROGRAM_START + bytes;
    return end < GINBOOT_AREA_END ? GINBOOT_AREA_END : end;
}

/* A buffer that lies entirely above `area_end`, so the copy of the exit
   program can't overwrite it; NULL when there is no such memory */
static uint32_t *exit_alloc(size_t bytes, uintptr_t area_end)
{
    uint32_t *p = (uint32_t *)memalign(CACHE_LINE, (bytes + CACHE_LINE - 1) & ~(size_t)(CACHE_LINE - 1));
    if (p && (uintptr_t)p < area_end)
    {
        free(p);
        return NULL;
    }
    return p;
}

/* Whether the image holds a Ginsu context block, as GinBoot does (and a
   scrambled or foreign 1ST_READ.BIN doesn't). The "SNIG" header itself is
   not compared, for the same reason as in ginsu_started(). */
static int ginboot_valid(const uint32_t *img, size_t words)
{
    size_t i;
    for (i = 0; i + 4 <= words; i++)
        if (img[i + 1] == GCX_VERSION_ID && img[i + 2] == GCX_VERIFY_ID && img[i + 3] == GCX_SIZE)
            return 1;
    return 0;
}

/*
 * A boot binary on a CD-R (MIL-CD, the Ginsu discs' 1ST_READ.BIN) is stored
 * scrambled, as the BIOS requires; read as a file it must be unscrambled.
 * libbincheck (src/bincheck, from KallistiOS' utils/bincheck) tells whether
 * it is, and unscrambles it. Returns the image to run: img itself, or its
 * unscrambled copy (img is then freed); NULL when out of memory.
 */
static uint32_t *exit_descramble(uint32_t *img, size_t size, size_t words, const char *path)
{
    bincheck_result_t r;
    uint32_t *plain;

    if (!bincheck_analyze_buffer((const uint8_t *)img, size, NULL, &r) || !r.is_scrambled)
        return img;                     /* unscrambled (or too small to tell): as it is */
    if (!(plain = exit_alloc(words * 4, exit_area_end(size))))
    {
        printf("exit: cannot place the descrambled %s\n", path);
        free(img);
        return NULL;
    }
    plain[words - 1] = 0;
    if (!bincheck_descramble_buffer((const uint8_t *)img, (uint8_t *)plain, size))
    {
        printf("exit: cannot descramble %s\n", path);
        free(plain);
        free(img);
        return NULL;
    }
    printf("exit: %s descrambled\n", path);
    free(img);
    return plain;
}

/* The exit program read from its file; NULL when it can't be used */
static uint32_t *exit_from_file(const char *path, size_t *words)
{
    uint32_t *img = NULL;
    size_t size, n = 0;
    file_t f;

    *words = 0;
    f = fs_open(path, O_RDONLY);
    if (f == FILEHND_INVALID)
    {
        printf("exit: %s not found\n", path);
        return NULL;
    }
    size = fs_total(f);
    if (size == (size_t)-1 || size == 0 || size > EXIT_MAX_SIZE)
        printf("exit: %s has an unexpected size\n", path);
    else if (!(img = exit_alloc(size, exit_area_end(size))))
        printf("exit: cannot place %s\n", path);
    else
    {
        n = (size + 3) / 4;
        img[n - 1] = 0;                 /* a partial last word is padded with zeroes */
        if ((size_t)fs_read(f, img, size) != size)
            printf("exit: cannot read %s\n", path);
        else if (!(img = exit_descramble(img, size, n, path)))
            n = 0;                      /* freed by exit_descramble */
        else if (!exit_program_path[0] && !ginboot_valid(img, n))
            printf("exit: %s is not GinBoot\n", path);  /* only the implicit Ginsu file is checked */
        else
            *words = n;
        if (!*words)
        {
            free(img);                  /* free(NULL) is fine */
            img = NULL;
        }
    }
    fs_close(f);
    return img;
}

#ifdef HAVE_EXIT_EMBED
/* The exit program embedded at build time (make EXITPROGRAM_EMBED=...);
   NULL when it can't be used */
static uint32_t *exit_from_build(size_t *words)
{
    size_t n = (size_t)(exitprog_inv_end - exitprog_inv), i;
    uint32_t *img;

    if (n * 4 > EXIT_MAX_SIZE || !(img = exit_alloc(n * 4, exit_area_end(n * 4))))
    {
        printf("exit: cannot place the embedded %s\n", exit_embed_name);
        return NULL;
    }
    for (i = 0; i < n; i++)
        img[i] = ~exitprog_inv[i];
    *words = n;
    return img;
}
#endif

/* Starts the exit program image; only returns (with img freed) if it cannot run */
static void start_exit_program(uint32_t *img, size_t words, const char *from)
{
    size_t code = (size_t)((const uint8_t *)exitgo_end - (const uint8_t *)exitgo_start);
    uint32_t *tramp = exit_alloc(code, exit_area_end(words * 4));
    void (*go)(const uint32_t *, uint32_t);

    if (!tramp)
    {
        printf("exit: cannot place the exit code\n");
        free(img);
        return;
    }
    memcpy(tramp, exitgo_start, code);
    printf("exit: starting the exit program from %s (%u bytes)\n", from, (unsigned)(words * 4));

    storage_unmount();
    arch_shutdown();                    /* KOS drivers off, interrupts off */
    dcache_wback_range((uintptr_t)img, words * 4);
    dcache_wback_range((uintptr_t)tramp, code);

    go = (void (*)(const uint32_t *, uint32_t))P2(tramp);
    go((const uint32_t *)P2(img), (uint32_t)words);
}

/* Only returns when no exit program could be started */
static void launch_exit_program(void)
{
    size_t words = 0;
    const char *path = exit_file();
    uint32_t *img = path ? exit_from_file(path, &words) : NULL;

    if (img)
        start_exit_program(img, words, path);
#ifdef HAVE_EXIT_EMBED
    img = exit_from_build(&words);
    if (img)
        start_exit_program(img, words, "the build");
#endif
}

void potato_exit(void)
{
    launch_exit_program();              /* only returns if no exit program can run */
    storage_unmount();
    if (storage_has_dcload())
        arch_exit();                    /* back to dc-tool */
    arch_menu();                        /* BIOS menu */
}
