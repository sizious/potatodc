/*
 * platform.c - PotatoDC storage and exit paths (KallistiOS).
 *
 * Storage (normal mode): /cd is always there, /pc when dcload is attached;
 * an SD card adapter (serial port) is mounted on /sd and, in builds made
 * with IDE=1, a G1 ATA (IDE) device on /ide; first FAT partition of each.
 *
 * Exit, in this order:
 *   - GinBoot, when the build embeds it (make GINBOOT=...): the Intro
 *     Collection / Manifest disc gets its menu back without the BIOS,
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
/* Ginsu launch context                                                    */
/* ---------------------------------------------------------------------- */
/*
 * When a Ginsu menu launcher (Manifest) starts a program, GINXFER.BIN parses the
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
/* GinBoot                                                                 */
/* ---------------------------------------------------------------------- */

#ifdef HAVE_GINBOOT
/*
 * The GinBoot binary is stored with all bits inverted (ginboot.o, created by Makefile).
 * GinBoot contains a Ginsu context block of 0x2000 bytes starting with "SNIG";
 * when Manifest executes PotatoDC, GINXFER.BIN searches the loaded binary for
 * such a block and overwrites it. Storing it plain would result in corruption before
 * PotatoDC begins executing (see exit loader documentation).
 */
extern const uint32_t ginboot_inv[], ginboot_inv_end[];
extern const uint32_t exitgo_start[], exitgo_end[];

#define PROGRAM_START    0x8C010000u    /* where a Dreamcast program runs (PotatoDC, GinBoot) */
#define GINBOOT_AREA_END 0x8C02C000u    /* GinBoot is copied to PROGRAM_START.. */
void arch_shutdown(void);           /* kernel/arch/dreamcast/kernel/init.c */
#define P2(a) ((((uintptr_t)(a)) & 0x1FFFFFFFu) | 0xA0000000u)

/* What Exit goes back to, for the player (GinBoot starts the disc's menu) */
const char *exit_target_name(void) { return "the main program"; }

static void launch_ginboot(void)
{
    size_t words = (size_t)(ginboot_inv_end - ginboot_inv);
    size_t code = (size_t)((const uint8_t *)exitgo_end - (const uint8_t *)exitgo_start);
    uint32_t *img = (uint32_t *)memalign(CACHE_LINE, words * sizeof *img);
    uint32_t *tramp = (uint32_t *)memalign(CACHE_LINE, (code + CACHE_LINE - 1) & ~(size_t)(CACHE_LINE - 1));
    void (*go)(const uint32_t *, uint32_t);
    size_t i;

    if (!img || !tramp || (uintptr_t)img < GINBOOT_AREA_END || (uintptr_t)tramp < GINBOOT_AREA_END
        || words * 4 > GINBOOT_AREA_END - PROGRAM_START)
    {
        printf("exit: cannot place GinBoot (img %p, code %p)\n", (void *)img, (void *)tramp);
        return;
    }
    for (i = 0; i < words; i++)
        img[i] = ~ginboot_inv[i];
    memcpy(tramp, exitgo_start, code);
    printf("exit: starting GinBoot (%u bytes)\n", (unsigned)(words * 4));

    storage_unmount();
    arch_shutdown();                    /* KOS drivers off, interrupts off */
    dcache_wback_range((uintptr_t)img, words * 4);
    dcache_wback_range((uintptr_t)tramp, code);

    go = (void (*)(const uint32_t *, uint32_t))P2(tramp);
    go((const uint32_t *)P2(img), (uint32_t)words);
}
#else
const char *exit_target_name(void)
{
    return storage_has_dcload() ? "dcload" : "the Dreamcast menu";
}
#endif

void potato_exit(void)
{
#ifdef HAVE_GINBOOT
    launch_ginboot();                   /* only returns if it cannot run */
#endif
    storage_unmount();
    if (storage_has_dcload())
        arch_exit();                    /* back to dc-tool */
    arch_menu();                        /* BIOS menu */
}
