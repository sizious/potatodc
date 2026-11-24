/*
 * save.c - Manages game saves on physical VMUs.
 *
 * VMU games write save data into flash memory (via FM_WRT_EX or direct BIOS
 * routines). PotatoDC preserves these modifications within standard VMU data files:
 *
 *   Filename:   PDC + 8-digit hexadecimal CRC-32 of the original program file,
 *               ensuring unique save files per game across any memory card.
 *   Header:     "PotatoDC save", game description, and potato icon; displays
 *               like a standard save file in the Dreamcast memory card manager.
 *   Payload:    'PDCS' header, version, page count, CRC-32 and file size of the
 *               original program file, followed by each modified 128-byte page: u16 index + 128 bytes.
 *
 * Saves are committed 2 s after the last flash write (a real VMU saves
 * everything at once; waiting avoids one write per page), and when the program
 * stops or PotatoDC exits. When launching
 * a program, all memory cards (A1..D2) are scanned for matching save data; saves are applied
 * only if both CRC and file size match.
 */
#include <kos.h>
#include <dc/vmufs.h>
#include <dc/vmu_pkg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/vmu.h"
#include "save.h"

#define PAGE            VMUE_FM_PAGE  /* the flash page: what a save holds of a change */
#define SAVE_DELAY_MS   2000
#define SAVE_MAX_BLOCKS 40          /* refuse bigger saves (a VMU has 200 blocks) */

/* The save's payload, little-endian (see the top of this file) */
#define SAVE_MAGIC      "PDCS"
#define SAVE_MAGIC_LEN  4
#define SAVE_VERSION    4           /* offsets: u16, SAVE_FORMAT */
#define SAVE_PAGES      6           /* u16: the pages that follow */
#define SAVE_CRC        8           /* u32: CRC-32 of the program file */
#define SAVE_SIZE       12          /* u32: its size */
#define SAVE_HEADER     16          /* then SAVE_PAGES entries: */
#define SAVE_ENTRY      (2 + PAGE)  /* u16 page index, then the page */
#define SAVE_FORMAT     1

/* The VMU file's icon (vmu_pkg_t): 32x32, 4 bits per pixel */
#define ICON_W          32
#define ICON_BYTES      (ICON_W * ICON_W / 2)
#define ICON_COLORS     16

static uint8_t   *g_orig;           /* the program as loaded (to find changed pages) */
static uint32_t   g_size, g_crc;
static uint32_t   g_span;           /* g_size rounded up to whole blocks: what the game may write */
static char       g_name[VMUE_NAME_LEN + 1];   /* VMU file name of the save */
static char       g_desc[VMUE_DESC_LEN + 1];
static uint32_t   g_writes_saved;   /* vmu->flash_writes at the last save/load */
static uint64_t   g_last_change;    /* ms, when flash_writes last moved */
static uint32_t   g_last_writes;
static char       g_status[40] = "";
static uint32_t   g_saved_crc;      /* CRC-32 of the payload on the VMU (skip identical writes) */
static int        g_saved_ok;

const char *save_status(void) { return g_status; }

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    int k;
    while (n--)
    {
        c ^= *p++;
        for (k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

/* The VMU chosen in the menu: 0 = Auto (any), 1..8 = A1, A2, B1 ... D2 */
static int        g_card;

static const char *const g_card_names[9] = { "Auto", "A1", "A2", "B1", "B2", "C1", "C2", "D1", "D2" };

void save_set_card(int c)        { g_card = c >= 0 && c <= 8 ? c : 0; }
int  save_get_card(void)         { return g_card; }
const char *save_card_name(int c) { return g_card_names[c >= 0 && c <= 8 ? c : 0]; }

/* Memory card i (0..7 = A1..D2), or NULL if absent or if another
   VMU slot is selected in the menu */
static maple_device_t *card(int i, char where[3])
{
    maple_device_t *d;
    if (g_card && i != g_card - 1)
        return NULL;
    d = maple_enum_dev(i / 2, 1 + i % 2);
    if (!d || !(d->info.functions & MAPLE_FUNC_MEMCARD))
        return NULL;
    where[0] = (char)('A' + i / 2);
    where[1] = (char)('1' + i % 2);
    where[2] = 0;
    return d;
}

maple_device_t *save_card(char where[3])
{
    int i;
    for (i = 0; i < 8; i++)
    {
        maple_device_t *d = card(i, where);
        if (d)
            return d;
    }
    return NULL;
}

int save_cards_present(char *out, size_t size)
{
    int i, n = 0;
    out[0] = 0;
    for (i = 0; i < 8; i++)
    {
        maple_device_t *d = maple_enum_dev(i / 2, 1 + i % 2);
        if (d && (d->info.functions & MAPLE_FUNC_MEMCARD))
        {
            size_t l = strlen(out);
            snprintf(out + l, size - l, "%s%s", n ? " " : "", g_card_names[i + 1]);
            n++;
        }
    }
    return n;
}

static void no_vmu_status(void)
{
    if (g_card)
        snprintf(g_status, sizeof g_status, "Save: no VMU %s", g_card_names[g_card]);
    else
        strcpy(g_status, "Save: no VMU");
}

/* 32x32 4-bit icon: a potato (palette ARGB4444) */
static void potato_icon(vmu_pkg_t *pkg, uint8_t icon[ICON_BYTES])
{
    static const uint16_t pal[ICON_COLORS] = {
        0x0000, 0xF321, 0xF853, 0xFA74, 0xFC96, 0xF532, 0xFFFF
    };
    int x, y;
    memcpy(pkg->icon_pal, pal, sizeof pal);
    for (y = 0; y < ICON_W; y++)
        for (x = 0; x < ICON_W; x++)
        {
            /* tilted ellipse, a lighter top-left, three eyes */
            float dx = (x - 16.0f) / 13.5f, dy = (y - 17.0f) / 10.0f;
            float r = dx * dx + dy * dy + 0.25f * dx * dy;
            int c = 0;
            if (r < 1.0f)       c = 2;
            if (r < 0.82f)      c = 3;
            if (r < 0.82f && dx + dy < -0.45f) c = 4;
            if (r >= 0.82f && r < 1.0f && dx + dy > 0.3f) c = 1;
            if ((x == 11 && y == 14) || (x == 20 && y == 20) || (x == 22 && y == 12)) c = 5;
            if (x == 10 && y == 13 && c) c = 6;
            if (x & 1) icon[(y * ICON_W + x) / 2] |= (uint8_t)c;
            else       icon[(y * ICON_W + x) / 2] = (uint8_t)(c << 4);
        }
}

static uint32_t rd16(const uint8_t *p) { return (uint32_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (rd16(p + 2) << 16); }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, v); wr16(p + 2, v >> 16); }

/* Apply a save payload; 1 if it was for this program */
static int apply(vmue_state *vmu, const uint8_t *p, int n)
{
    int pages, i;
    if (n < SAVE_HEADER || memcmp(p, SAVE_MAGIC, SAVE_MAGIC_LEN) || p[SAVE_VERSION] != SAVE_FORMAT)
        return 0;
    pages = (int)rd16(p + SAVE_PAGES);
    if (rd32(p + SAVE_CRC) != g_crc || rd32(p + SAVE_SIZE) != g_size
        || n < SAVE_HEADER + pages * SAVE_ENTRY)
        return 0;
    for (i = 0; i < pages; i++)
    {
        const uint8_t *e = p + SAVE_HEADER + i * SAVE_ENTRY;
        uint32_t at = rd16(e) * PAGE;
        if (at + PAGE <= g_span)
            memcpy(vmu->flash + at, e + 2, PAGE);
    }
    return 1;
}

void save_start(vmue_state *vmu, const uint8_t *vms, uint32_t size, const char *desc)
{
    int i;
    char where[3];
    int found;

    save_stop(vmu);
    g_saved_ok = 0;
    g_size = size;
    g_crc = crc32(vms, size);
    g_span = (size + VMUE_BLOCK_SIZE - 1) & ~(uint32_t)(VMUE_BLOCK_SIZE - 1);  /* whole blocks */
    if (g_span > VMUE_GAME_AREA)
        g_span = VMUE_GAME_AREA;
    g_orig = (uint8_t *)calloc(1, g_span);
    if (g_orig)
        memcpy(g_orig, vms, size < g_span ? size : g_span);
    snprintf(g_name, sizeof g_name, "PDC%08lX", (unsigned long)g_crc);
    snprintf(g_desc, sizeof g_desc, "%s", desc);
    no_vmu_status();

    for (i = 0, found = 0; i < 8; i++)
    {
        maple_device_t *d = card(i, where);
        void *buf = NULL;
        int len = 0;
        vmu_pkg_t pkg;
        if (!d)
            continue;
        if (!found++)
            snprintf(g_status, sizeof g_status, "Save: VMU %s", where);
        if (vmufs_read(d, g_name, &buf, &len) < 0)
            continue;
        if (vmu_pkg_parse((uint8_t *)buf, (size_t)len, &pkg) == 0 && apply(vmu, pkg.data, pkg.data_len))
        {
            snprintf(g_status, sizeof g_status, "Save: loaded, VMU %s", where);
            g_saved_crc = crc32(pkg.data, (uint32_t)pkg.data_len);
            g_saved_ok = 1;
            printf("save: %s loaded from VMU %s\n", g_name, where);
            free(buf);
            break;
        }
        free(buf);
    }
    g_writes_saved = g_last_writes = vmu->flash_writes;
    g_last_change = 0;
}

/* forget the payload CRC when a new program starts (set in save_start) */

/* Build and write the save now; returns 0 written, 1 nothing to write
   (identical to the save on the VMU), -1 failed */
static int write_save(vmue_state *vmu)
{
    uint32_t pages = g_span / PAGE, i, changed = 0;
    uint8_t *payload, *p, *pkgdata = NULL, *blocks;
    uint8_t icon[ICON_BYTES];
    int pkglen = 0, rv = -1, c, size;
    vmu_pkg_t pkg;
    char where[3];

    if (!g_orig)
        return -1;
    for (i = 0; i < pages; i++)
        if (memcmp(vmu->flash + i * PAGE, g_orig + i * PAGE, PAGE))
            changed++;
    payload = (uint8_t *)malloc(SAVE_HEADER + changed * SAVE_ENTRY);
    if (!payload)
        return -1;
    memcpy(payload, SAVE_MAGIC, SAVE_MAGIC_LEN);
    wr16(payload + SAVE_VERSION, SAVE_FORMAT);
    wr16(payload + SAVE_PAGES, changed);
    wr32(payload + SAVE_CRC, g_crc);
    wr32(payload + SAVE_SIZE, g_size);
    p = payload + SAVE_HEADER;
    for (i = 0; i < pages; i++)
        if (memcmp(vmu->flash + i * PAGE, g_orig + i * PAGE, PAGE))
        {
            wr16(p, i);
            memcpy(p + 2, vmu->flash + i * PAGE, PAGE);
            p += SAVE_ENTRY;
        }

    if (g_saved_ok && crc32(payload, (uint32_t)(p - payload)) == g_saved_crc)
    {
        free(payload);                      /* same as the save on the VMU: no write */
        return 1;
    }

    memset(&pkg, 0, sizeof pkg);
    strcpy(pkg.desc_short, "PotatoDC save");
    snprintf(pkg.desc_long, sizeof pkg.desc_long, "%s", g_desc);
    strcpy(pkg.app_id, "POTATODC");
    pkg.icon_cnt = 1;
    pkg.icon_anim_speed = 0;
    pkg.eyecatch_type = VMUPKG_EC_NONE;
    pkg.data_len = (int)(p - payload);
    pkg.data = payload;
    memset(icon, 0, sizeof icon);
    potato_icon(&pkg, icon);
    pkg.icon_data = icon;

    if (vmu_pkg_build(&pkg, &pkgdata, &pkglen) < 0)
    {
        free(payload);
        strcpy(g_status, "Save: failed");
        return -1;
    }
    size = (pkglen + VMUE_BLOCK_SIZE - 1) & ~(VMUE_BLOCK_SIZE - 1);   /* whole blocks */
    if (size / VMUE_BLOCK_SIZE > SAVE_MAX_BLOCKS)
    {
        snprintf(g_status, sizeof g_status, "Save: too big (%d blocks)", size / VMUE_BLOCK_SIZE);
        free(pkgdata); free(payload);
        return -1;
    }
    blocks = (uint8_t *)calloc(1, (size_t)size);
    if (blocks)
    {
        memcpy(blocks, pkgdata, (size_t)pkglen);
        no_vmu_status();
        /* the card that has the save already, else the first one it fits on */
        for (c = 0; c < 2 && rv < 0; c++)
            for (i = 0; i < 8 && rv < 0; i++)
            {
                maple_device_t *d = card((int)i, where);
                vmu_dir_t *ents = NULL;
                int nents = 0, has = 0, k;
                if (!d)
                    continue;
                if (vmufs_readdir(d, &ents, &nents) == 0)
                    for (k = 0; k < nents; k++)
                        if (ents[k].filetype && !strncmp(ents[k].filename, g_name, VMUE_NAME_LEN))
                            has = 1;
                free(ents);
                if (c == 0 && !has)
                    continue;
                if (vmufs_write(d, g_name, blocks, size, VMUFS_OVERWRITE) == 0)
                {
                    rv = 0;
                    g_saved_crc = crc32(pkg.data, (uint32_t)pkg.data_len);
                    g_saved_ok = 1;
                    snprintf(g_status, sizeof g_status, "Save: saved, VMU %s", where);
                    printf("save: %s (%lu pages, %d blocks) on VMU %s\n", g_name,
                           (unsigned long)changed, size / VMUE_BLOCK_SIZE, where);
                }
                else
                    snprintf(g_status, sizeof g_status, "Save: VMU %s full?", where);
            }
        free(blocks);
    }
    free(pkgdata);
    free(payload);
    return rv;
}

int save_poll(vmue_state *vmu, int busy)
{
    uint64_t now = timer_ms_gettime64();
    if (!g_orig)
        return 0;
    if (vmu->flash_writes != g_last_writes)
    {
        g_last_writes = vmu->flash_writes;
        g_last_change = now;
    }
    if (!busy && g_last_writes != g_writes_saved && now - g_last_change >= SAVE_DELAY_MS)
        return save_flush(vmu);
    return 0;
}

int save_flush(vmue_state *vmu)
{
    char before[sizeof g_status];
    int rv;
    if (!g_orig || vmu->flash_writes == g_writes_saved)
        return 0;
    g_writes_saved = vmu->flash_writes;          /* even on failure: no retry loop */
    memcpy(before, g_status, sizeof before);
    strcpy(g_status, "Saving...");
    rv = write_save(vmu);
    if (rv == 1)
        memcpy(g_status, before, sizeof before); /* unchanged: keep what was shown */
    return rv == 0 ? 1 : rv == 1 ? 0 : -1;
}

void save_stop(vmue_state *vmu)
{
    if (g_orig)
        save_flush(vmu);
    free(g_orig);
    g_orig = NULL;
}

/*
 * PotatoDC's settings: POTATODC.SYS, a small VMU data file (2 blocks, the
 * potato icon, "PotatoDC settings"). Its payload is made and read by
 * main.c; here it is only found, read and written.
 */
#define SETTINGS_FILE "POTATODC.SYS"

int settings_read(uint8_t *out, int max, char where[3], int *port, int *unit)
{
    int i;
    for (i = 0; i < 8; i++)                 /* A1, A2, B1 ... D2: the first one that has it */
    {
        maple_device_t *d = maple_enum_dev(i / 2, 1 + i % 2);
        void *buf = NULL;
        int len = 0, n = -1;
        vmu_pkg_t pkg;
        if (!d || !(d->info.functions & MAPLE_FUNC_MEMCARD))
            continue;
        if (vmufs_read(d, SETTINGS_FILE, &buf, &len) < 0)
            continue;
        if (vmu_pkg_parse((uint8_t *)buf, (size_t)len, &pkg) == 0 && pkg.data_len > 0)
        {
            n = pkg.data_len < max ? pkg.data_len : max;
            memcpy(out, pkg.data, (size_t)n);
            where[0] = (char)('A' + i / 2);
            where[1] = (char)('1' + i % 2);
            where[2] = 0;
            *port = i / 2;
            *unit = 1 + i % 2;
        }
        free(buf);
        if (n >= 0)
        {
            printf("settings: %s found on VMU %s\n", SETTINGS_FILE, where);   /* main.c checks it */
            return n;
        }
    }
    return -1;
}

int settings_write(const uint8_t *data, int len, char where[3], int *port, int *unit)
{
    vmu_pkg_t pkg;
    uint8_t icon[ICON_BYTES], *pkgdata = NULL, *blocks;
    int pkglen = 0, size, i, rv = -1, tried = 0;

    memset(&pkg, 0, sizeof pkg);
    strcpy(pkg.desc_short, "PotatoDC");     /* 16 characters at most */
    strcpy(pkg.desc_long, "PotatoDC settings");
    strcpy(pkg.app_id, "POTATODC");
    pkg.icon_cnt = 1;
    pkg.eyecatch_type = VMUPKG_EC_NONE;
    pkg.data_len = len;
    pkg.data = data;
    memset(icon, 0, sizeof icon);
    potato_icon(&pkg, icon);
    pkg.icon_data = icon;
    if (vmu_pkg_build(&pkg, &pkgdata, &pkglen) < 0)
        return -2;
    size = (pkglen + VMUE_BLOCK_SIZE - 1) & ~(VMUE_BLOCK_SIZE - 1);   /* whole blocks */
    blocks = (uint8_t *)calloc(1, (size_t)size);
    if (!blocks)
    {
        free(pkgdata);
        return -2;
    }
    memcpy(blocks, pkgdata, (size_t)pkglen);

    /* the VMU it was loaded from or last saved to, else the VMU chosen in
       the menu (Auto: the first one it fits on) */
    if (*port >= 0)
    {
        maple_device_t *d = maple_enum_dev(*port, *unit);
        if (d && (d->info.functions & MAPLE_FUNC_MEMCARD))
        {
            tried = 1;
            where[0] = (char)('A' + *port);
            where[1] = (char)('0' + *unit);
            where[2] = 0;
            if (vmufs_write(d, SETTINGS_FILE, blocks, size, VMUFS_OVERWRITE) == 0)
                rv = 0;
        }
    }
    for (i = 0; i < 8 && rv < 0; i++)
    {
        maple_device_t *d = card(i, where);
        if (!d)
            continue;
        tried = 1;
        if (vmufs_write(d, SETTINGS_FILE, blocks, size, VMUFS_OVERWRITE) == 0)
        {
            rv = 0;
            *port = i / 2;
            *unit = 1 + i % 2;
        }
    }
    if (rv == 0)
        printf("settings: %s (%d blocks) saved on VMU %s\n", SETTINGS_FILE, size / VMUE_BLOCK_SIZE, where);
    else if (!tried)
        rv = -1;                            /* no VMU at all */
    else
        rv = -2;                            /* not written (full?) */
    free(blocks);
    free(pkgdata);
    return rv;
}

/* The program's current file, saves included (for copy to VMU) */
const uint8_t *save_current(const vmue_state *vmu, uint32_t *size)
{
    if (!g_orig)
        return NULL;
    *size = g_size;
    return vmu->flash;
}
