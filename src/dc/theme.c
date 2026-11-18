/*
 * theme.c - PotatoDC themes: background, bitmap font, icons, layout.
 *
 * Both are Sega PVR files, as made by DOSPVR for the Manifest menu:
 *
 *   BKGND.PVR  any size/format the PVR takes (Manifest: 512x512 twiddled
 *              RGB565), stretched over the whole 640x480 screen;
 *   FONT.PVR   512x512 twiddled ARGB4444 atlas, Manifest layout: 24x24 cells,
 *              21 per row, codes 32..255 (cell = code - 32), each glyph 16x16
 *              plus a baked 2 px black shadow, white on transparent so the
 *              vertex colour tints it.
 *
 * plus button icons (BTN_*.PVR, 32x32) and THEME.INI (layout, colours).
 * They are read from the romdisk folder /rd/THEME (and in normal mode a
 * POTATODC folder on SD, disc or PC); without them PotatoDC keeps its flat
 * background and the BIOS font. See themes/README.md.
 */
#include <kos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#include "theme.h"

typedef struct
{
    pvr_ptr_t tex;
    int       w, h;
    int       fmt;      /* PVR_TXRFMT_* */
} pvr_image;

static pvr_image g_bg, g_font, g_splash;
static char     *g_credits;         /* CREDITS.TXT of the theme, or NULL */
static int draw_fullscreen(const pvr_image *im, float z);

#define FONT_PITCH   24
#define FONT_COLS    (512 / FONT_PITCH)
#define FONT_CELL    18     /* glyph 16 + shadow 2 */
#define FONT_FIRST   32

/* Read a .PVR file (optional GBIX chunk, then PVRT) into video memory. */
static int load_pvr(const char *path, pvr_image *img)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf, *p;
    long n;
    int pixfmt, datafmt, fmt;

    memset(img, 0, sizeof *img);
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *)memalign(32, (size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n)
    {
        fclose(f);
        free(buf);
        return -1;
    }
    fclose(f);

    p = buf;
    if (n >= 16 && !memcmp(p, "GBIX", 4))
        p += 8 + (p[4] | (p[5] << 8));
    if (p + 16 > buf + n || memcmp(p, "PVRT", 4))
    {
        printf("theme: %s is not a PVR file\n", path);
        free(buf);
        return -1;
    }
    pixfmt  = p[8];
    datafmt = p[9];
    img->w  = p[12] | (p[13] << 8);
    img->h  = p[14] | (p[15] << 8);
    p += 16;

    switch (pixfmt)
    {
        case 0:  fmt = PVR_TXRFMT_ARGB1555; break;
        case 1:  fmt = PVR_TXRFMT_RGB565;   break;
        case 2:  fmt = PVR_TXRFMT_ARGB4444; break;
        default: fmt = -1;
    }
    if (datafmt == 1)       fmt |= PVR_TXRFMT_TWIDDLED;      /* square twiddled */
    else if (datafmt == 9)  fmt |= PVR_TXRFMT_NONTWIDDLED;   /* rectangle */
    else                    fmt = -1;
    if (fmt < 0 || p + img->w * img->h * 2 > buf + n)
    {
        printf("theme: %s: unsupported PVR format %d/%d\n", path, pixfmt, datafmt);
        free(buf);
        return -1;
    }

    img->fmt = fmt;
    img->tex = pvr_mem_malloc((size_t)img->w * img->h * 2);
    if (img->tex)
        pvr_txr_load(p, img->tex, (size_t)img->w * img->h * 2);
    free(buf);
    printf("theme: %s %dx%d\n", path, img->w, img->h);
    return img->tex ? 0 : -1;
}

/* ---------------------------------------------------------------------- */
/* Layout (THEME.INI)                                                      */
/* ---------------------------------------------------------------------- */

/* Defaults: the Manifest menu's zones, so a theme without THEME.INI (or
   Manifest's own BKGND.PVR) lines up with its panels. */
theme_layout g_theme;

static void layout_defaults(theme_layout *t)
{
    static const theme_box title = { 32,  64, 36,  1, 16, 16 };
    static const theme_box list  = { 32,  96, 36, 10, 16, 16 };
    static const theme_box desc  = { 32, 304, 28,  6, 16, 16 };
    static const theme_box info  = { 496, 304, 8,  6, 16, 16 };
    static const theme_box copy  = { 32, 112, 46,  4, 13, 24 };
    static const theme_box help  = { 24, 440, 36,  1, 12, 32 };

    memset(t, 0, sizeof *t);
    t->font_size = 16;
    t->text      = 0xFFFFFFFF;
    t->dim       = 0xFF787878;
    t->light     = 0xFFC8C8C8;
    t->highlight = 0xFFFFE678;
    t->error     = 0xFFFF7878;
    t->ok        = 0xFF00FF00;
    t->bar       = 0x40FFFFFF;
    t->lcd_on    = 0xFF222C3A;
    t->lcd_off   = 0xFFA4B49C;
    t->bezel     = 0xFF303840;
    t->title = title;  t->list = list;  t->desc = desc;
    t->info = info;    t->copy = copy;  t->help = help;
    t->bar_x = 8;      t->bar_w = 624;
    t->cursor_x = -1;
    t->arrows_x = 600; t->arrow_up_y = 87; t->arrow_down_y = 232;
    t->lcd_x = 200;    t->lcd_y = 101;     t->lcd_scale = 5;  t->lcd_bezel = 6;
    t->icons_show = 1; t->icons_size = 16; t->icons_gap = 2;
    t->prog_x = 32;    t->prog_y = 232;    t->prog_w = 576;   t->prog_h = 12;
    t->help_icon = 32; t->help_gap = 16;
}

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

/* "#RRGGBB" or "#AARRGGBB" */
static uint32_t parse_color(const char *v)
{
    unsigned long c;
    if (*v == '#') v++;
    c = strtoul(v, NULL, 16);
    return strlen(v) <= 6 ? (uint32_t)(0xFF000000ul | c) : (uint32_t)c;
}

static void set_box(theme_box *b, const char *key, int v)
{
    if (!strcmp(key, "x")) b->x = v;
    else if (!strcmp(key, "y")) b->y = v;
    else if (!strcmp(key, "cols")) b->cols = v;
    else if (!strcmp(key, "lines") || !strcmp(key, "rows")) b->lines = v;
    else if (!strcmp(key, "size")) b->size = v;
    else if (!strcmp(key, "row_height")) b->row_h = v;
}

/*
 * THEME.INI: "[section]" then "key = value" lines; ';' or '#' at the start
 * of a line is a comment; numbers are pixels, colours #RRGGBB or #AARRGGBB.
 * Unknown keys are ignored, missing ones keep their default.
 */
static void load_ini(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[160], sect[32] = "";
    if (!f) return;
    while (fgets(line, sizeof line, f))
    {
        char *s = trim(line), *eq, *k, *v;
        int n;
        if (!*s || *s == ';' || *s == '#') continue;
        if (*s == '[')
        {
            char *e = strchr(s, ']');
            if (e) *e = 0;
            snprintf(sect, sizeof sect, "%s", trim(s + 1));
            continue;
        }
        eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        k = trim(s);
        v = trim(eq + 1);
        if (strchr(v, ';')) *strchr(v, ';') = 0, v = trim(v);
        n = atoi(v);

        if (!strcmp(sect, "theme"))
        {
            if (!strcmp(k, "font_size")) g_theme.font_size = n;
        }
        else if (!strcmp(sect, "colors"))
        {
            uint32_t c = parse_color(v);
            if (!strcmp(k, "text")) g_theme.text = c;
            else if (!strcmp(k, "dim")) g_theme.dim = c;
            else if (!strcmp(k, "light")) g_theme.light = c;
            else if (!strcmp(k, "highlight")) g_theme.highlight = c;
            else if (!strcmp(k, "error")) g_theme.error = c;
            else if (!strcmp(k, "ok")) g_theme.ok = c;
            else if (!strcmp(k, "bar")) g_theme.bar = c;
            else if (!strcmp(k, "lcd_on")) g_theme.lcd_on = c;
            else if (!strcmp(k, "lcd_off")) g_theme.lcd_off = c;
            else if (!strcmp(k, "bezel")) g_theme.bezel = c;
        }
        else if (!strcmp(sect, "title"))       set_box(&g_theme.title, k, n);
        else if (!strcmp(sect, "description")) set_box(&g_theme.desc, k, n);
        else if (!strcmp(sect, "info"))        set_box(&g_theme.info, k, n);
        else if (!strcmp(sect, "copy"))        set_box(&g_theme.copy, k, n);
        else if (!strcmp(sect, "list"))
        {
            if (!strcmp(k, "bar_x")) g_theme.bar_x = n;
            else if (!strcmp(k, "bar_width")) g_theme.bar_w = n;
            else if (!strcmp(k, "cursor_x")) g_theme.cursor_x = n;
            else if (!strcmp(k, "arrows_x")) g_theme.arrows_x = n;
            else if (!strcmp(k, "arrow_up_y")) g_theme.arrow_up_y = n;
            else if (!strcmp(k, "arrow_down_y")) g_theme.arrow_down_y = n;
            else set_box(&g_theme.list, k, n);
        }
        else if (!strcmp(sect, "lcd"))
        {
            if (!strcmp(k, "x")) g_theme.lcd_x = !strcmp(v, "center") ? -1 : n;
            else if (!strcmp(k, "y")) g_theme.lcd_y = n;
            else if (!strcmp(k, "scale")) g_theme.lcd_scale = (float)atof(v);
            else if (!strcmp(k, "bezel")) g_theme.lcd_bezel = n;
        }
        else if (!strcmp(sect, "icons"))
        {
            if (!strcmp(k, "show")) g_theme.icons_show = n;
            else if (!strcmp(k, "size")) g_theme.icons_size = n;
            else if (!strcmp(k, "gap")) g_theme.icons_gap = n;
        }
        else if (!strcmp(sect, "progress"))
        {
            if (!strcmp(k, "x")) g_theme.prog_x = n;
            else if (!strcmp(k, "y")) g_theme.prog_y = n;
            else if (!strcmp(k, "width")) g_theme.prog_w = n;
            else if (!strcmp(k, "height")) g_theme.prog_h = n;
        }
        else if (!strcmp(sect, "help"))
        {
            if (!strcmp(k, "icon")) g_theme.help_icon = n;
            else if (!strcmp(k, "gap")) g_theme.help_gap = n;
            else set_box(&g_theme.help, k, n);
        }
    }
    fclose(f);
    /* keep the values usable */
    if (g_theme.list.lines < 1) g_theme.list.lines = 1;
    if (g_theme.list.lines > 30) g_theme.list.lines = 30;
    if (g_theme.lcd_scale < 1) g_theme.lcd_scale = 1;          /* apply_layout() also fits it on screen */
    if (g_theme.font_size < 4) g_theme.font_size = 16;
    printf("theme: %s\n", path);
}

/* ---------------------------------------------------------------------- */
/* Files of a theme folder                                                 */
/* ---------------------------------------------------------------------- */

static const char *const g_icon_names[ICON_COUNT] = {
    "BTN_A", "BTN_B", "BTN_X", "BTN_Y", "BTN_STR", "BTN_DPUD", "BTN_DPLR",
    "BTN_L", "BTN_R", "CURSOR", "ARROW_UP", "ARROW_DN"
};
static pvr_image g_icons[ICON_COUNT];

static void replace(pvr_image *dst, const char *dir, const char *name)
{
    char path[64];
    pvr_image img;
    snprintf(path, sizeof path, "%s/%s.PVR", dir, name);
    if (load_pvr(path, &img) == 0)
    {
        if (dst->tex) pvr_mem_free(dst->tex);
        *dst = img;
    }
}

/* Load what a theme folder has; a file found replaces the one loaded before
   (so a theme on the SD card overrides the built-in one). THEME.INI is read
   over the defaults, not over an earlier THEME.INI. */
static void load_dir(const char *dir)
{
    char path[64];
    int i;
    FILE *f;
    replace(&g_bg, dir, "BKGND");
    replace(&g_splash, dir, "SPLASH");
    replace(&g_font, dir, "FONT");
    for (i = 0; i < ICON_COUNT; i++)
        replace(&g_icons[i], dir, g_icon_names[i]);
    snprintf(path, sizeof path, "%s/CREDITS.TXT", dir);
    f = fopen(path, "rb");
    if (f)
    {
        long n;
        fseek(f, 0, SEEK_END);
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n > 0 && n < 16384)
        {
            char *s = (char *)malloc((size_t)n + 1);
            if (s && fread(s, 1, (size_t)n, f) == (size_t)n)
            {
                s[n] = 0;
                free(g_credits);
                g_credits = s;
            }
            else
                free(s);
        }
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/THEME.INI", dir);
    f = fopen(path, "r");
    if (f)
    {
        fclose(f);
        layout_defaults(&g_theme);
        load_ini(path);
    }
}

void theme_load(void)
{
    layout_defaults(&g_theme);
    load_dir("/rd/THEME");
}

/* Normal mode: a POTATODC folder on the SD card, the disc or the PC
   (dcload) overrides the built-in theme, to try designs without rebuilding. */
void theme_load_external(void)
{
    static const char *dirs[] = { "/pc/POTATODC", "/cd/POTATODC", "/sd/POTATODC" };
    unsigned i;
    for (i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
    {
        DIR *d = opendir(dirs[i]);
        if (!d) continue;
        closedir(d);
        load_dir(dirs[i]);
    }
}

int theme_draw_background(float z) { return draw_fullscreen(&g_bg, z); }
int theme_draw_splash(float z)     { return draw_fullscreen(&g_splash, z); }
int theme_has_splash(void)         { return g_splash.tex != NULL; }

const char *theme_credits(void) { return g_credits; }

int theme_has_icon(int icon)
{
    return icon >= 0 && icon < ICON_COUNT && g_icons[icon].tex != NULL;
}

int theme_draw_icon(int icon, float x, float y, float size, float z)
{
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    pvr_vertex_t v;
    pvr_image *im;

    if (!theme_has_icon(icon))
        return 0;
    im = &g_icons[icon];
    pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, im->fmt, im->w, im->h, im->tex, PVR_FILTER_BILINEAR);
    cxt.gen.alpha = PVR_ALPHA_ENABLE;
    cxt.blend.src = PVR_BLEND_SRCALPHA;
    cxt.blend.dst = PVR_BLEND_INVSRCALPHA;
    cxt.txr.env = PVR_TXRENV_MODULATE;
    cxt.txr.alpha = PVR_TXRALPHA_ENABLE;
    pvr_poly_compile(&hdr, &cxt);
    pvr_prim(&hdr, sizeof hdr);
    v.argb = 0xFFFFFFFF; v.oargb = 0; v.z = z;
    v.flags = PVR_CMD_VERTEX;     v.x = x;        v.y = y;        v.u = 0; v.v = 0; pvr_prim(&v, sizeof v);
    v.x = x + size; v.u = 1;                                                       pvr_prim(&v, sizeof v);
    v.x = x;        v.y = y + size; v.u = 0; v.v = 1;                              pvr_prim(&v, sizeof v);
    v.flags = PVR_CMD_VERTEX_EOL; v.x = x + size; v.u = 1;                         pvr_prim(&v, sizeof v);
    return 1;
}

int theme_has_font(void)
{
    return g_font.tex != NULL;
}

int theme_has_background(void)
{
    return g_bg.tex != NULL;
}

static void vertex(pvr_vertex_t *v, int flags, float x, float y, float u, float vv)
{
    v->flags = flags; v->x = x; v->y = y; v->u = u; v->v = vv;
    pvr_prim(v, sizeof *v);
}

static int draw_fullscreen(const pvr_image *im, float z)
{
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    pvr_vertex_t v;

    if (!im->tex)
        return 0;
    pvr_poly_cxt_txr(&cxt, PVR_LIST_OP_POLY, im->fmt, im->w, im->h, im->tex, PVR_FILTER_BILINEAR);
    cxt.txr.env = PVR_TXRENV_REPLACE;
    pvr_poly_compile(&hdr, &cxt);
    pvr_prim(&hdr, sizeof hdr);
    {
        /* A rectangle texture of at least 640x480 (tools/png2pvr.py makes
           1024x512 from a 640x480 PNG) is drawn 1:1 from its top-left
           corner; anything else (Manifest's 512x512) is stretched. */
        float u1 = 1.0f, v1 = 1.0f;
        if ((im->fmt & PVR_TXRFMT_NONTWIDDLED) && im->w >= 640 && im->h >= 480)
        {
            u1 = 640.0f / im->w;
            v1 = 480.0f / im->h;
        }
        v.argb = 0xFFFFFFFF; v.oargb = 0; v.z = z;
        vertex(&v, PVR_CMD_VERTEX, 0, 0, 0, 0);
        vertex(&v, PVR_CMD_VERTEX, 640, 0, u1, 0);
        vertex(&v, PVR_CMD_VERTEX, 0, 480, 0, v1);
        vertex(&v, PVR_CMD_VERTEX_EOL, 640, 480, u1, v1);
    }
    return 1;
}

/* Text: one polygon header (TR list), then any number of strings. */
static float g_text_z;

void theme_text_begin(float z)
{
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;

    g_text_z = z;
    if (!g_font.tex)
        return;
    pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, g_font.fmt, g_font.w, g_font.h, g_font.tex, PVR_FILTER_BILINEAR);
    cxt.gen.alpha = PVR_ALPHA_ENABLE;
    cxt.blend.src = PVR_BLEND_SRCALPHA;
    cxt.blend.dst = PVR_BLEND_INVSRCALPHA;
    cxt.txr.env = PVR_TXRENV_MODULATE;
    cxt.txr.alpha = PVR_TXRALPHA_ENABLE;
    pvr_poly_compile(&hdr, &cxt);
    pvr_prim(&hdr, sizeof hdr);
}

/* s at (x, y), size px per character (the atlas glyphs are 16 px). */
void theme_text(float x, float y, float size, uint32_t argb, const char *str)
{
    const unsigned char *s = (const unsigned char *)str;
    float cell = FONT_CELL * size / 16.0f, uv = FONT_CELL / 512.0f;
    pvr_vertex_t v;

    if (!g_font.tex || !s)
        return;
    v.oargb = 0;
    v.z = g_text_z;
    v.argb = argb;
    for (; *s; s++, x += size)
    {
        int idx = *s - FONT_FIRST;
        float u0, v0;
        if (*s <= FONT_FIRST)
            continue;
        u0 = (float)((idx % FONT_COLS) * FONT_PITCH) / 512.0f;
        v0 = (float)((idx / FONT_COLS) * FONT_PITCH) / 512.0f;
        vertex(&v, PVR_CMD_VERTEX, x, y, u0, v0);
        vertex(&v, PVR_CMD_VERTEX, x + cell, y, u0 + uv, v0);
        vertex(&v, PVR_CMD_VERTEX, x, y + cell, u0, v0 + uv);
        vertex(&v, PVR_CMD_VERTEX_EOL, x + cell, y + cell, u0 + uv, v0 + uv);
    }
}
