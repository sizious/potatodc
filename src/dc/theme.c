/*
 * theme.c - PotatoDC themes: backgrounds, bitmap font, icons, and layout.
 *
 * Visual assets use Sega PVR format, matching DOSPVR output for Manifest:
 *
 *   main.pvr   Supported PVR dimensions/formats (Manifest's bkgnd.pvr, 512x512
 *              twiddled RGB565, is also accepted), stretched across 640x480;
 *   font.pvr   512x512 twiddled ARGB4444 font atlas in Manifest layout: 24x24 cells,
 *              21 per row, covering ASCII 32..255 (cell = code - 32), 16x16 glyphs
 *              in white on transparent so vertex coloring tints text; PotatoDC
 *              adds custom borders ([theme] font_edge; see font_apply_edge).
 *
 * Includes button icons (btn_*.pvr, 32x32) and theme.ini (layout and palette).
 * Assets are read from romdisk (/rd/theme) or from an external theme folder on
 * SD card, optical disc, or host PC in normal mode; if omitted, PotatoDC falls back
 * to its built-in plain interface. See themes/README.md.
 */
#include <kos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <png/png.h>

#include "theme.h"
#include "platform.h"
#include "../core/vmu.h"

typedef struct
{
    pvr_ptr_t tex;
    int       w, h;
    int       fmt;      /* PVR_TXRFMT_* */
} pvr_image;

static pvr_image g_bg, g_menu_bg, g_about_bg, g_font, g_splash;
static char     *g_credits;         /* about.txt of the theme, or NULL */
static int draw_fullscreen(const pvr_image *im, float z);

#define FONT_PITCH   24
#define FONT_TEX     512    /* the FONT atlas: FONT_TEX x FONT_TEX */
#define FONT_COLS    (FONT_TEX / FONT_PITCH)
#define FONT_GLYPH   16     /* a glyph, in its cell's top-left corner */
#define FONT_CELL    18     /* drawn as is (font_edge = font): the glyph + a 2 px edge */
#define FONT_FIRST   32
#define FONT_LAST    255
#define FONT_GFX_FIRST 0xB0  /* graphics characters (shades, box drawing, blocks): */
#define FONT_GFX_LAST  0xDF  /* no edge, so they still tile */

/*
 * Font borders ([theme] font_edge): the white pixels of FONT are extracted
 * into a bitmask during loading, and the atlas is procedurally regenerated with
 * an outline (default), drop shadow, or left unbordered. Setting font_edge = font
 * preserves the texture as-is for fonts with pre-rendered borders. When regenerated,
 * glyphs are offset by FONT_PAD px into their cells to allow border drawing on the top
 * and left (g_font_pad). Graphical characters 0xB0-0xDF are excluded to preserve tiling.
 */
#define FONT_PAD     3

/* Limits on what a theme may ask for */
#define LIST_ROWS_MAX  30     /* [list] rows: a 640x480 screen of 16 px rows */
#define FONT_SIZE_MIN  4      /* smaller: [theme] font_size is ignored */
#define ABOUT_TXT_MAX  16384  /* about.txt: a bigger one is not read */
/* Sega .PVR file: "PVRT" header (after an optional "GBIX" block: "GBIX", a
   32-bit length, then that many bytes) */
#define GBIX_LEN        4      /* the length's offset */
#define GBIX_HEADER     8      /* the block's data follows */
#define PVRT_PIXFMT     8      /* PVRT_PIX_* */
#define PVRT_DATAFMT    9      /* PVRT_DATA_* */
#define PVRT_WIDTH      12     /* 16 bits */
#define PVRT_HEIGHT     14     /* 16 bits */
#define PVRT_HEADER     16     /* the pixels follow */
#define PVRT_PIX_ARGB1555  0
#define PVRT_PIX_RGB565    1
#define PVRT_PIX_ARGB4444  2
#define PVRT_DATA_TWIDDLED  1  /* square, twiddled */
#define PVRT_DATA_RECT      9  /* rectangle, not twiddled */

static uint8_t g_font_mask[FONT_TEX * FONT_TEX / 8];
static int     g_font_mask_ok;     /* the mask is the current FONT's */
static int     g_font_loading;     /* replace() is loading FONT */
static int     g_font_pad;         /* 0: FONT as drawn; FONT_PAD: redrawn */

static void font_mask_set(int x, int y)
{
    g_font_mask[(y * FONT_TEX + x) >> 3] |= (uint8_t)(1 << (x & 7));
}

static int font_mask_get(int x, int y)
{
    if (x < 0 || y < 0 || x >= FONT_TEX || y >= FONT_TEX)
        return 0;
    return g_font_mask[(y * FONT_TEX + x) >> 3] >> (x & 7) & 1;
}

/* glyph pixel: opaque and light (the edge is dark) */
static int font_glyph_px(int a, int r, int g, int b)
{
    return a >= 128 && r * 299 + g * 587 + b * 114 >= 128 * 1000;
}

/* index of (x, y) in a square twiddled texture (y in the low bit) */
static unsigned twiddle(unsigned x, unsigned y)
{
    unsigned i = 0, b;
    for (b = 0; b < 10; b++)
        i |= ((y >> b) & 1) << (2 * b) | ((x >> b) & 1) << (2 * b + 1);
    return i;
}

/* The mask from a 512x512 ARGB4444 font.pvr (twiddled or not) */
static void font_mask_from_4444(const uint8_t *p, int twiddled)
{
    int x, y;
    memset(g_font_mask, 0, sizeof g_font_mask);
    for (y = 0; y < FONT_TEX; y++)
        for (x = 0; x < FONT_TEX; x++)
        {
            unsigned i = twiddled ? twiddle((unsigned)x, (unsigned)y) : (unsigned)(y * FONT_TEX + x);
            unsigned v = p[i * 2] | (p[i * 2 + 1] << 8);
            if (font_glyph_px((v >> 12) * 17, (v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17))
                font_mask_set(x, y);
        }
    g_font_mask_ok = 1;
}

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
    buf = (uint8_t *)memalign(CACHE_LINE, (size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n)
    {
        fclose(f);
        free(buf);
        return -1;
    }
    fclose(f);

    p = buf;
    if (n >= PVRT_HEADER && !memcmp(p, "GBIX", 4))
        p += GBIX_HEADER + (p[GBIX_LEN] | (p[GBIX_LEN + 1] << 8));
    if (p + PVRT_HEADER > buf + n || memcmp(p, "PVRT", 4))
    {
        printf("theme: %s is not a PVR file\n", path);
        free(buf);
        return -1;
    }
    pixfmt  = p[PVRT_PIXFMT];
    datafmt = p[PVRT_DATAFMT];
    img->w  = p[PVRT_WIDTH] | (p[PVRT_WIDTH + 1] << 8);
    img->h  = p[PVRT_HEIGHT] | (p[PVRT_HEIGHT + 1] << 8);
    p += PVRT_HEADER;

    switch (pixfmt)
    {
        case PVRT_PIX_ARGB1555: fmt = PVR_TXRFMT_ARGB1555; break;
        case PVRT_PIX_RGB565:   fmt = PVR_TXRFMT_RGB565;   break;
        case PVRT_PIX_ARGB4444: fmt = PVR_TXRFMT_ARGB4444; break;
        default: fmt = -1;
    }
    if (datafmt == PVRT_DATA_TWIDDLED)   fmt |= PVR_TXRFMT_TWIDDLED;
    else if (datafmt == PVRT_DATA_RECT)  fmt |= PVR_TXRFMT_NONTWIDDLED;
    else                    fmt = -1;
    if (fmt < 0 || p + img->w * img->h * 2 > buf + n)
    {
        printf("theme: %s: unsupported PVR format %d/%d\n", path, pixfmt, datafmt);
        free(buf);
        return -1;
    }

    img->fmt = fmt;
    if (g_font_loading && pixfmt == PVRT_PIX_ARGB4444 && img->w == FONT_TEX && img->h == FONT_TEX)
        font_mask_from_4444(p, datafmt == PVRT_DATA_TWIDDLED);
    img->tex = pvr_mem_malloc((size_t)img->w * img->h * 2);
    if (img->tex)
        pvr_txr_load(p, img->tex, (size_t)img->w * img->h * 2);
    free(buf);
    printf("theme: %s %dx%d\n", path, img->w, img->h);
    return img->tex ? 0 : -1;
}

/* ---------------------------------------------------------------------- */
/* Layout (theme.ini)                                                      */
/* ---------------------------------------------------------------------- */

/* Defaults: the Manifest menu's zones, so a theme without theme.ini (or
   Manifest's own bkgnd.pvr) lines up with its panels. */
theme_layout g_theme;

/* a key theme.ini did not set (see play_boxes): every byte UNSET_BYTE, so a
   whole box can be marked with memset */
#define UNSET_BYTE 0x80
#define UNSET ((int)0x80808080)

static void layout_defaults(theme_layout *t)
{
    static const theme_box title = { 32,  64, 36,  1, 16, 16 };
    static const theme_box list  = { 32,  96, 36, 10, 16, 16 };
    static const theme_box desc  = { 32, 304, 28,  6, 16, 16 };
    static const theme_box info  = { 496, 304, 8,  6, 16, 16 };
    static const theme_box copy  = { 32, 112, 46,  4, 13, 24 };
    static const theme_box help  = { 24, 440, 36,  1, 12, 32 };

    memset(t, 0, sizeof *t);
    t->font_size = FONT_GLYPH;
    t->font_edge = FONT_EDGE_OUTLINE;
    t->font_edge_size = 2;
    t->font_edge_color = 0xFF000000;
    t->text     = 0xFFFFFFFF;
    t->dim       = 0xFF787878;
    t->light     = 0xFFC8C8C8;
    t->highlight = 0xFFFFE678;
    t->error     = 0xFFFF7878;
    t->ok        = 0xFF00FF00;
    t->bar       = 0x40FFFFFF;
    t->lcd_on    = 0xFF222C3A;
    t->lcd_off   = 0xFFA4B49C;
    t->bezel     = THEME_BEZEL_DEFAULT;
    t->name      = 0xFFFFE678;
    t->popup     = 0xE0181818;
    t->popup_border = 0xFFC8C8C8;
    t->popup_x = 96; t->popup_y = 168; t->popup_w = 448; t->popup_h = 112;
    t->popup_text.x = 112; t->popup_text.y = 184; t->popup_text.cols = 26;
    t->popup_text.lines = 4; t->popup_text.size = 16; t->popup_text.row_h = 20;
    t->title = title;  t->list = list;  t->desc = desc;
    t->info = info;    t->copy = copy;  t->help = help;
    /* [play_description] / [play_info]: each key not given is taken from
       [description] / [info] when the INI is read */
    memset(&t->play_desc, UNSET_BYTE, sizeof t->play_desc);   /* every key UNSET */
    memset(&t->play_info, UNSET_BYTE, sizeof t->play_info);
    memset(&t->credits, UNSET_BYTE, sizeof t->credits);
    t->credits_arrows_x = t->credits_arrow_up_y = t->credits_arrow_down_y = UNSET;
    t->credits_title = 1;
    t->credits_help = 1;
    t->credits_ver_x = -1;                  /* the version is the credits' first line */
    t->credits_ver_y = 448;
    t->credits_ver_size = 16;
    t->bar_x = 8;      t->bar_w = 624;
    t->cursor_x = -1;
    t->arrows_x = 600; t->arrow_up_y = 87; t->arrow_down_y = 232;
    t->lcd_x = 200;    t->lcd_y = 101;     t->lcd_scale = 5;  t->lcd_bezel = 6;
    t->icons_show = 1; t->icons_size = 16; t->icons_gap = 2;
    t->prog_x = 32;    t->prog_y = 232;    t->prog_w = 576;   t->prog_h = 12;
    t->prog_color = 0xFF60D060;             t->prog_back = 0x80000000;
    t->help_icon = 32; t->help_gap = 16;
    t->version.x = 16; t->version.y = 456; t->version.size = 12;
    t->version.cols = 20; t->version.lines = 1; t->version.row_h = 12;
    t->about_status.x = 32; t->about_status.y = 400; t->about_status.size = 12;
    t->about_status.cols = 40; t->about_status.lines = 0; t->about_status.row_h = 16;
}

/* The play screen's boxes: the keys not set take [description] / [info] */
static void inherit(theme_box *b, const theme_box *from)
{
    int *d = &b->x;
    const int *s = &from->x;
    unsigned i;
    for (i = 0; i < sizeof *b / sizeof(int); i++)
        if (d[i] == UNSET)
            d[i] = s[i];
}

static void play_boxes(theme_layout *t)
{
    inherit(&t->play_desc, &t->desc);
    inherit(&t->play_info, &t->info);
    inherit(&t->credits, &t->list);
    if (t->credits_arrows_x == UNSET)     t->credits_arrows_x = t->arrows_x;
    if (t->credits_arrow_up_y == UNSET)   t->credits_arrow_up_y = t->arrow_up_y;
    if (t->credits_arrow_down_y == UNSET) t->credits_arrow_down_y = t->arrow_down_y;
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
    return strlen(v) <= 6 ? (uint32_t)(ARGB_OPAQUE | c) : (uint32_t)c;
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
 * theme.ini: "[section]" then "key = value" lines; ';' or '#' at the start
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
            else if (!strcmp(k, "font_edge"))
                g_theme.font_edge = !strcmp(v, "shadow") ? FONT_EDGE_SHADOW
                                  : !strcmp(v, "outline") ? FONT_EDGE_OUTLINE
                                  : !strcmp(v, "none") ? FONT_EDGE_NONE
                                  : !strcmp(v, "font") ? FONT_EDGE_FONT : g_theme.font_edge;
            else if (!strcmp(k, "font_edge_size")) g_theme.font_edge_size = n;
            else if (!strcmp(k, "font_edge_color")) g_theme.font_edge_color = parse_color(v);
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
            else if (!strcmp(k, "name")) g_theme.name = c;
            else if (!strcmp(k, "entry")) g_theme.entry = c;
            else if (!strcmp(k, "popup")) g_theme.popup = c;
            else if (!strcmp(k, "popup_border")) g_theme.popup_border = c;
            else if (!strcmp(k, "popup_text")) g_theme.popup_fg = c;
            else if (!strcmp(k, "version")) g_theme.version_color = c;
        }
        else if (!strcmp(sect, "title"))       set_box(&g_theme.title, k, n);
        else if (!strcmp(sect, "description")) set_box(&g_theme.desc, k, n);
        else if (!strcmp(sect, "info"))        set_box(&g_theme.info, k, n);
        else if (!strcmp(sect, "play_description")) set_box(&g_theme.play_desc, k, n);
        else if (!strcmp(sect, "play_info"))   set_box(&g_theme.play_info, k, n);
        else if (!strcmp(sect, "about"))
        {
            if (!strcmp(k, "arrows_x")) g_theme.credits_arrows_x = n;
            else if (!strcmp(k, "arrow_up_y")) g_theme.credits_arrow_up_y = n;
            else if (!strcmp(k, "arrow_down_y")) g_theme.credits_arrow_down_y = n;
            else if (!strcmp(k, "title")) g_theme.credits_title = n;
            else if (!strcmp(k, "help")) g_theme.credits_help = n;
            else if (!strcmp(k, "version_x")) g_theme.credits_ver_x = n;
            else if (!strcmp(k, "version_y")) g_theme.credits_ver_y = n;
            else if (!strcmp(k, "version_size")) g_theme.credits_ver_size = n;
            else set_box(&g_theme.credits, k, n);
        }
        else if (!strcmp(sect, "copy"))        set_box(&g_theme.copy, k, n);
        else if (!strcmp(sect, "version"))     set_box(&g_theme.version, k, n);
        else if (!strcmp(sect, "about_status")) set_box(&g_theme.about_status, k, n);
        else if (!strcmp(sect, "popup"))
        {
            /* the box: x, y, width, height; its text: text_x, text_y, cols, lines, size, row_height */
            if (!strcmp(k, "x")) g_theme.popup_x = n;
            else if (!strcmp(k, "y")) g_theme.popup_y = n;
            else if (!strcmp(k, "width")) g_theme.popup_w = n;
            else if (!strcmp(k, "height")) g_theme.popup_h = n;
            else if (!strcmp(k, "text_x")) g_theme.popup_text.x = n;
            else if (!strcmp(k, "text_y")) g_theme.popup_text.y = n;
            else set_box(&g_theme.popup_text, k, n);
        }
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
            else if (!strcmp(k, "color")) g_theme.prog_color = parse_color(v);
            else if (!strcmp(k, "background")) g_theme.prog_back = parse_color(v);
        }
        else if (!strcmp(sect, "help"))
        {
            if (!strcmp(k, "icon")) g_theme.help_icon = n;
            else if (!strcmp(k, "gap")) g_theme.help_gap = n;
            else set_box(&g_theme.help, k, n);
        }
    }
    fclose(f);
    play_boxes(&g_theme);
    /* keep the values usable */
    if (g_theme.list.lines < 1) g_theme.list.lines = 1;
    if (g_theme.list.lines > LIST_ROWS_MAX) g_theme.list.lines = LIST_ROWS_MAX;
    if (g_theme.lcd_scale < 1) g_theme.lcd_scale = 1;          /* apply_layout() also fits it on screen */
    if (g_theme.font_size < FONT_SIZE_MIN) g_theme.font_size = FONT_GLYPH;
    if (g_theme.font_edge_size < 1) g_theme.font_edge_size = 1;
    if (g_theme.font_edge_size > FONT_PAD) g_theme.font_edge_size = FONT_PAD;
    printf("theme: %s\n", path);
}

/* ---------------------------------------------------------------------- */
/* Files of a theme folder                                                 */
/* ---------------------------------------------------------------------- */

static const char *const g_icon_names[ICON_COUNT] = {
    "btn_a", "btn_b", "btn_x", "btn_y", "btn_str", "btn_dpud", "btn_dplr",
    "btn_l", "btn_r", "cursor", "arrow_up", "arrow_dn"
};
static pvr_image g_icons[ICON_COUNT];

/* What a theme image is used for: decides the texture format of a PNG */
enum { KIND_BG, KIND_FONT, KIND_ICON };

#define TEX_MIN     8          /* the PowerVR's texture sizes: powers of two, */
#define TEX_MAX     1024       /* 8 to 1024 */
#define BG_TEX_W    1024       /* a 640x480 background: the texture it is kept in */
#define BG_TEX_H    512

static int pow2(int v)
{
    return v >= TEX_MIN && v <= TEX_MAX && (v & (v - 1)) == 0;
}

/*
 * Load a .PNG (libpng) into video memory, with the rules of tools/png2pvr.py:
 * a background (MAIN, MENU, ABOUT, SPLASH) is 640x480, kept in a 1024x512 RGB565 texture
 * and drawn 1:1, or any power-of-two size, stretched; the font is 512x512 and
 * icons a power-of-two size, ARGB4444 (their transparency is kept).
 */
static int load_png(const char *path, pvr_image *img, int kind)
{
    png_image im;
    uint8_t *rgba;
    uint16_t *tex;
    int w, h, tw, th, x, y;

    memset(img, 0, sizeof *img);
    memset(&im, 0, sizeof im);
    im.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&im, path))
        return -1;
    im.format = PNG_FORMAT_RGBA;
    w = (int)im.width;
    h = (int)im.height;
    if (kind == KIND_BG && w == SCREEN_W && h == SCREEN_H)
        tw = BG_TEX_W, th = BG_TEX_H;
    else if (pow2(w) && pow2(h) && (kind != KIND_FONT || (w == FONT_TEX && h == FONT_TEX)))
        tw = w, th = h;
    else
    {
        printf("theme: %s: %dx%d is not a size PotatoDC can use (%s)\n", path, w, h,
               kind == KIND_BG ? "640x480 or a power of two" : kind == KIND_FONT ? "512x512" : "a power of two");
        png_image_free(&im);
        return -1;
    }
    rgba = (uint8_t *)malloc(PNG_IMAGE_SIZE(im));
    tex = (uint16_t *)memalign(CACHE_LINE, (size_t)tw * th * sizeof *tex);
    if (!rgba || !tex || !png_image_finish_read(&im, NULL, rgba, 0, NULL))
    {
        printf("theme: %s: cannot read it (%s)\n", path, im.message);
        png_image_free(&im);
        free(rgba);
        free(tex);
        return -1;
    }
    memset(tex, 0, (size_t)tw * th * 2);
    if (kind == KIND_FONT)
    {
        memset(g_font_mask, 0, sizeof g_font_mask);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
            {
                const uint8_t *s = rgba + ((size_t)y * w + x) * 4;
                if (font_glyph_px(s[3], s[0], s[1], s[2]))
                    font_mask_set(x, y);
            }
        g_font_mask_ok = 1;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
        {
            const uint8_t *s = rgba + ((size_t)y * w + x) * 4;
            tex[y * tw + x] = kind == KIND_BG
                ? (uint16_t)(((s[0] >> 3) << 11) | ((s[1] >> 2) << 5) | (s[2] >> 3))
                : (uint16_t)(((s[3] >> 4) << 12) | ((s[0] >> 4) << 8) | ((s[1] >> 4) << 4) | (s[2] >> 4));
        }
    free(rgba);
    img->w = tw;
    img->h = th;
    img->fmt = (kind == KIND_BG ? PVR_TXRFMT_RGB565 : PVR_TXRFMT_ARGB4444) | PVR_TXRFMT_NONTWIDDLED;
    img->tex = pvr_mem_malloc((size_t)tw * th * 2);
    if (img->tex)
        pvr_txr_load(tex, img->tex, (size_t)tw * th * 2);
    free(tex);
    if (img->tex)
        printf("theme: %s %dx%d (PNG)\n", path, w, h);
    else
        printf("theme: %s: no room left in video memory\n", path);
    return img->tex ? 0 : -1;
}

/* Opens dir/file: the lowercase name, as stage_theme.sh writes them, else
   the same name in uppercase (an external theme folder made by hand, on a
   case-sensitive file system). path gets the name opened; NULL when neither
   is there. */
static FILE *theme_fopen(const char *dir, const char *file, const char *mode, char *path, size_t size)
{
    char upper[32];
    size_t i;
    FILE *f;
    snprintf(path, size, "%s/%s", dir, file);
    if ((f = fopen(path, mode)) != NULL)
        return f;
    for (i = 0; file[i] && i < sizeof upper - 1; i++)
        upper[i] = (char)toupper((unsigned char)file[i]);
    upper[i] = 0;
    snprintf(path, size, "%s/%s", dir, upper);
    return fopen(path, mode);
}

/* name.pvr, else name.png; replaces what was loaded before */
static void replace(pvr_image *dst, const char *dir, const char *name, int kind)
{
    char path[64], file[24];
    pvr_image img;
    FILE *f;
    int pvr = 1;
    /* the file there, if any: name.pvr, else name.png */
    snprintf(file, sizeof file, "%s.pvr", name);
    f = theme_fopen(dir, file, "rb", path, sizeof path);
    if (!f)
    {
        pvr = 0;
        snprintf(file, sizeof file, "%s.png", name);
        f = theme_fopen(dir, file, "rb", path, sizeof path);
    }
    if (!f)
        return;
    fclose(f);
    /* free the one it replaces first: video memory has no room for two
       640x480 backgrounds more than the theme's own */
    if (dst->tex)
        pvr_mem_free(dst->tex);
    memset(dst, 0, sizeof *dst);
    if (kind == KIND_FONT)
    {
        g_font_mask_ok = 0;                 /* set again if this one gives a mask */
        g_font_pad = 0;
        g_font_loading = 1;
    }
    if ((pvr ? load_pvr(path, &img) : load_png(path, &img, kind)) == 0)
        *dst = img;
    g_font_loading = 0;
}

/* Redraw the font atlas with theme.ini's edge (see FONT_PAD), once the
   theme's files and theme.ini are all loaded. FONT_EDGE_FONT for a FONT
   already redrawn (a theme folder's theme.ini, without a FONT of its own):
   its white pixels only, all that is left of it. */
static void font_apply_edge(void)
{
    int style = g_theme.font_edge, n = g_theme.font_edge_size;
    uint32_t c = g_theme.font_edge_color;
    uint16_t edge, *tex;
    int idx, x, y;

    if (!g_font_mask_ok || !g_font.tex)
        return;
    if (style == FONT_EDGE_FONT)
    {
        if (!g_font_pad)
            return;                         /* the FONT as drawn is there */
        style = FONT_EDGE_NONE;
    }
    tex = (uint16_t *)memalign(CACHE_LINE, FONT_TEX * FONT_TEX * sizeof *tex);
    if (!tex)
        return;
    memset(tex, 0, FONT_TEX * FONT_TEX * 2);
    edge = (uint16_t)(((c >> 28) << 12) | ((c >> 20 & 15) << 8) | ((c >> 12 & 15) << 4) | (c >> 4 & 15));
    for (idx = 0; idx <= FONT_LAST - FONT_FIRST; idx++)
    {
        int cx = (idx % FONT_COLS) * FONT_PITCH, cy = (idx / FONT_COLS) * FONT_PITCH;
        int code = idx + FONT_FIRST, plain = code >= FONT_GFX_FIRST && code <= FONT_GFX_LAST;
        if (cy + FONT_PITCH > FONT_TEX)
            break;
        /* (x, y) in the new cell; the glyph's pixel is at (x - PAD, y - PAD) */
        for (y = 0; y < FONT_PITCH; y++)
            for (x = 0; x < FONT_PITCH; x++)
            {
                int gx = x - FONT_PAD, gy = y - FONT_PAD, on = 0, dx, dy;
                uint16_t *t = &tex[(cy + y) * FONT_TEX + cx + x];
                /* the old cell's glyph: inside it only (gx, gy >= 0) */
#define GLYPH(X, Y) ((X) >= 0 && (Y) >= 0 && (X) < FONT_PITCH - FONT_PAD && (Y) < FONT_PITCH - FONT_PAD \
                     && font_mask_get(cx + (X), cy + (Y)))
                if (GLYPH(gx, gy))
                {
                    *t = 0xFFFF;
                    continue;
                }
                if (plain || style == FONT_EDGE_NONE)
                    continue;
                if (style == FONT_EDGE_SHADOW)
                    on = GLYPH(gx - n, gy - n);
                else                        /* outline: a rounded n px around */
                    for (dy = -n; dy <= n && !on; dy++)
                        for (dx = -n; dx <= n && !on; dx++)
                            if (dx * dx + dy * dy <= n * n + 1)
                                on = GLYPH(gx + dx, gy + dy);
#undef GLYPH
                if (on)
                    *t = edge;
            }
    }
    pvr_mem_free(g_font.tex);
    g_font.tex = pvr_mem_malloc(FONT_TEX * FONT_TEX * 2);
    if (g_font.tex)
    {
        pvr_txr_load(tex, g_font.tex, FONT_TEX * FONT_TEX * 2);
        g_font.w = g_font.h = FONT_TEX;
        g_font.fmt = PVR_TXRFMT_ARGB4444 | PVR_TXRFMT_NONTWIDDLED;
        g_font_pad = FONT_PAD;
    }
    free(tex);
    printf("theme: font edge %d, %d px, #%08lX\n", style, n, (unsigned long)c);
}

/* Load what a theme folder has; a file found replaces the one loaded before
   (so a theme on the SD card overrides the built-in one). theme.ini is read
   over the defaults, not over an earlier theme.ini. */
static uint8_t g_vmu_icon[VMUE_LCD_BYTES];    /* 48x32, 1 bit per pixel, VMU LCD layout */
static int     g_has_vmu_icon;

/* The pictures of a theme folder */
static void load_images(const char *dir)
{
    char path[64];
    int i;
    FILE *f;
    /* vmuicon.bin: the 192-byte VMU picture made from vmuicon.bmp */
    f = theme_fopen(dir, "vmuicon.bin", "rb", path, sizeof path);
    if (f)
    {
        uint8_t buf[sizeof g_vmu_icon];
        if (fread(buf, 1, sizeof buf, f) == sizeof buf)
        {
            memcpy(g_vmu_icon, buf, sizeof buf);
            g_has_vmu_icon = 1;
        }
        fclose(f);
    }
    replace(&g_bg, dir, "bkgnd", KIND_BG);      /* Manifest's name for main */
    replace(&g_bg, dir, "main", KIND_BG);
    replace(&g_menu_bg, dir, "menu", KIND_BG);
    replace(&g_about_bg, dir, "about", KIND_BG);
    replace(&g_splash, dir, "splash", KIND_BG);
    replace(&g_font, dir, "font", KIND_FONT);
    for (i = 0; i < ICON_COUNT; i++)
        replace(&g_icons[i], dir, g_icon_names[i], KIND_ICON);
}

static void load_dir(const char *dir)
{
    char path[64];
    FILE *f;
    load_images(dir);
    f = theme_fopen(dir, "about.txt", "rb", path, sizeof path);
    if (f)
    {
        long n;
        fseek(f, 0, SEEK_END);
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n > 0 && n < ABOUT_TXT_MAX)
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
    f = theme_fopen(dir, "theme.ini", "r", path, sizeof path);
    if (f)
    {
        fclose(f);
        layout_defaults(&g_theme);
        load_ini(path);
    }
}

const uint8_t *theme_vmu_icon(void)
{
    return g_has_vmu_icon ? g_vmu_icon : NULL;
}

void theme_load(void)
{
    layout_defaults(&g_theme);
    play_boxes(&g_theme);
    load_dir("/rd/theme");
    font_apply_edge();
}

/* Normal mode: a theme folder on the SD card, the disc or the PC
   (dcload) overrides the built-in theme, to try designs without rebuilding. */
void theme_load_external(void)
{
    /* each folder in lowercase, else in uppercase (as for theme_fopen) */
    static const char *dirs[][2] = {
        { "/pc/theme", "/pc/THEME" }, { "/cd/theme", "/cd/THEME" }, { "/sd/theme", "/sd/THEME" }
    };
    unsigned i, k;
    int found = 0;
    for (i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        for (k = 0; k < 2; k++)
        {
            DIR *d = opendir(dirs[i][k]);
            if (!d) continue;
            closedir(d);
            load_dir(dirs[i][k]);
            found = 1;
            break;
        }
    if (found)
        font_apply_edge();                  /* their FONT or theme.ini */
}

int theme_draw_background(int screen, float z)
{
    if (screen == BG_ABOUT && g_about_bg.tex)
        return draw_fullscreen(&g_about_bg, z);
    if (screen != BG_PLAY && g_menu_bg.tex)
        return draw_fullscreen(&g_menu_bg, z);
    return draw_fullscreen(g_bg.tex ? &g_bg : &g_menu_bg, z);
}
int theme_draw_splash(float z)     { return draw_fullscreen(&g_splash, z); }
int theme_has_splash(void)         { return g_splash.tex != NULL; }

/* The splash is shown once: give its video memory back (call between scenes) */
void theme_free_splash(void)
{
    if (g_splash.tex)
        pvr_mem_free(g_splash.tex);
    memset(&g_splash, 0, sizeof g_splash);
}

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
    v.argb = ARGB_WHITE; v.oargb = 0; v.z = z;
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
    return g_bg.tex != NULL || g_menu_bg.tex != NULL;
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
        if ((im->fmt & PVR_TXRFMT_NONTWIDDLED) && im->w >= SCREEN_W && im->h >= SCREEN_H)
        {
            u1 = (float)SCREEN_W / im->w;
            v1 = (float)SCREEN_H / im->h;
        }
        v.argb = ARGB_WHITE; v.oargb = 0; v.z = z;
        vertex(&v, PVR_CMD_VERTEX, 0, 0, 0, 0);
        vertex(&v, PVR_CMD_VERTEX, SCREEN_W, 0, u1, 0);
        vertex(&v, PVR_CMD_VERTEX, 0, SCREEN_H, 0, v1);
        vertex(&v, PVR_CMD_VERTEX_EOL, SCREEN_W, SCREEN_H, u1, v1);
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
    /* the cell drawn: the glyph and its edge; a redrawn atlas has the glyph
       g_font_pad px into the cell, the edge all around it */
    int span = g_font_pad ? FONT_GLYPH + 2 * g_font_pad : FONT_CELL;
    float cell = span * size / FONT_GLYPH, uv = span / (float)FONT_TEX, off = g_font_pad * size / FONT_GLYPH;
    pvr_vertex_t v;

    if (!g_font.tex || !s)
        return;
    y -= off;
    x -= off;
    v.oargb = 0;
    v.z = g_text_z;
    v.argb = argb;
    for (; *s; s++, x += size)
    {
        int idx = *s - FONT_FIRST;
        float u0, v0;
        if (*s <= FONT_FIRST)
            continue;
        u0 = (float)((idx % FONT_COLS) * FONT_PITCH) / FONT_TEX;
        v0 = (float)((idx / FONT_COLS) * FONT_PITCH) / FONT_TEX;
        vertex(&v, PVR_CMD_VERTEX, x, y, u0, v0);
        vertex(&v, PVR_CMD_VERTEX, x + cell, y, u0 + uv, v0);
        vertex(&v, PVR_CMD_VERTEX, x, y + cell, u0, v0 + uv);
        vertex(&v, PVR_CMD_VERTEX_EOL, x + cell, y + cell, u0 + uv, v0 + uv);
    }
}
