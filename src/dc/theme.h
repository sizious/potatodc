#ifndef POTATODC_THEME_H
#define POTATODC_THEME_H

#include <stdint.h>

/* The screen PotatoDC draws (and theme.ini's coordinates) */
#define SCREEN_W 640
#define SCREEN_H 480

/* ARGB8888: alpha 255, and the vertex colour that leaves a texture as it is */
#define ARGB_OPAQUE 0xFF000000u
#define ARGB_WHITE  0xFFFFFFFFu

/* The VMU screen's frame, by default (and in the plain layout) */
#define THEME_BEZEL_DEFAULT 0xFF303840u

/*
 * A theme resides in a directory (embedded in romdisk as /rd/theme, or provided
 * via a theme folder on an SD card, optical disc, or host PC in normal mode):
 *   main.pvr    Main background image       font.pvr    Bitmap font atlas
 *   menu.pvr    Background for list, menu, credits, and copy screens
 *               (optional: MAIN is then used exclusively for gameplay)
 *   about.pvr   Background for About screen (optional: falls back to MENU or MAIN)
 *   btn_*.pvr   Button icons                theme.ini   Layout and color definitions
 *   splash.pvr  Splash screen (not in a build with GinBoot)
 *   about.txt   Additional text appended to About screen credits
 * See themes/README.md.
 */

/* [theme] font_edge: the font's own edge (as drawn in FONT), a drop shadow,
   an outline, or none */
enum { FONT_EDGE_FONT, FONT_EDGE_SHADOW, FONT_EDGE_OUTLINE, FONT_EDGE_NONE };

/* Button / list icons (btn_a.pvr, ... in the theme folder) */
enum
{
    ICON_A, ICON_B, ICON_X, ICON_Y, ICON_START, ICON_DPAD_UD, ICON_DPAD_LR,
    ICON_L, ICON_R, ICON_CURSOR, ICON_UP, ICON_DOWN, ICON_COUNT
};

/* A text block: top-left corner, characters per line, lines, px per character */
typedef struct
{
    int x, y, cols, lines, size, row_h;
} theme_box;

typedef struct
{
    int       font_size;                    /* px per character (atlas glyphs: 16) */
    int       font_edge, font_edge_size;    /* FONT_EDGE_*, 1-3 px (see theme.c) */
    uint32_t  font_edge_color;              /* outline / shadow colour */
    uint32_t  text, dim, light, highlight, error, ok, bar;   /* 0xAARRGGBB */
    uint32_t  lcd_on, lcd_off, bezel;
    uint32_t  name;                         /* a program's name in a menu hint */
    uint32_t  entry;                        /* "Device", "Folder" ... under the list; 0 = dim */
    uint32_t  popup, popup_border;          /* confirmation box: inside, 2 px frame */
    uint32_t  popup_fg;                     /* its question ([colors] popup_text); 0 = text */
    uint32_t  version_color;                /* "v1.000 (...)" on the splash screen; 0 = text */
    int       popup_x, popup_y, popup_w, popup_h;
    theme_box popup_text;                   /* its question, wrapped */
    theme_box title;                        /* path / program name */
    theme_box list;                         /* file list (lines = rows) */
    int       bar_x, bar_w;                 /* highlight bar */
    int       cursor_x;                     /* cursor icon, -1 = none */
    int       arrows_x, arrow_up_y, arrow_down_y;   /* scroll arrows, -1 = none */
    theme_box desc;                         /* description, controls */
    theme_box info;                         /* sound, exit target */
    theme_box play_desc, play_info;         /* the same on the play screen; lines 0 = hidden */
    theme_box credits;                      /* credits text ([list] for keys not set) */
    int       credits_arrows_x, credits_arrow_up_y, credits_arrow_down_y;
    int       credits_title, credits_help;  /* 0 = no title / help bar on the credits screen */
    int       credits_ver_x, credits_ver_y, credits_ver_size;  /* "PotatoDC v1.000 (...)" fixed there;
                                               x -1 = first line of the scrolling text instead */
    theme_box copy;                         /* copy to VMU text */
    int       lcd_x, lcd_y, lcd_bezel;      /* lcd_x -1 = centred */
    float     lcd_scale;                    /* 1 = native 48x32, ratio always kept */
    int       icons_show, icons_size, icons_gap;   /* VMU status icons under the screen */
    int       prog_x, prog_y, prog_w, prog_h;
    uint32_t  prog_color, prog_back;        /* progress bar: done part, the rest */
    theme_box help;                         /* help bar: x, y of the first icon, size = text */
    int       help_icon, help_gap;          /* icon size, space between items */
    theme_box version;                      /* "v1.000 (YYYYMMDD)" on the splash screen; lines 0 = none */
    theme_box about_status;                 /* About: "File: ...", "BIOS: ...", "Exit: ...";
                                               lines 0 = in the credits text instead */
} theme_layout;

extern theme_layout g_theme;

/* Load /rd/theme (call after pvr_init). */
void theme_load(void);
/* Normal mode, after the storage is mounted: /pc, /cd, /sd theme folders. */
void theme_load_external(void);

int  theme_has_font(void);
int  theme_has_background(void);
int  theme_has_icon(int icon);
int  theme_has_splash(void);
/* Free the splash image once it has been shown (or will not be). */
void theme_free_splash(void);
/* The picture for the real VMUs while no program runs (vmuicon.bin, 192
   bytes: 48x32, 6 bytes per row, left pixel = high bit), or NULL */
const uint8_t *theme_vmu_icon(void);
/* The theme's about.txt (text, lines separated by newlines), or NULL. */
const char *theme_credits(void);

/* Full-screen background / splash image in the opaque list; 0 if there is none.
   BG_PLAY: MAIN; BG_MENU (list, menu, copy): MENU, or MAIN; BG_ABOUT:
   ABOUT, or as BG_MENU. */
enum { BG_MENU, BG_PLAY, BG_ABOUT };
int  theme_draw_background(int screen, float z);
int  theme_draw_splash(float z);

/* An icon (TR list), size x size at (x, y); 0 if the theme has none. */
int  theme_draw_icon(int icon, float x, float y, float size, float z);

/* Text with the font.pvr atlas (TR list): theme_text_begin() once per frame,
 * then theme_text() per string; size = pixels per character (atlas: 16). */
void theme_text_begin(float z);
void theme_text(float x, float y, float size, uint32_t argb, const char *s);

#endif
