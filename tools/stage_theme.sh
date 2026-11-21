#!/bin/sh
# stage_theme.sh THEME_DIR OUT_DIR [BKGND_FILE] [FONT_FILE]
#
# Copies a PotatoDC theme folder into OUT_DIR (the romdisk's THEME folder):
#   THEME.INI          copied
#   CREDITS.TXT        copied (lines added to the credits screen)
#   NAME.PVR           copied (name upper-cased)
#   NAME.png           converted by png2pvr.py: BKGND / MENU / CREDITS / SPLASH -> bg,
#                      FONT -> font, anything else (BTN_*, CURSOR, ARROW_*) -> icon
#   VMUICON.bmp        converted by bmp2vmu.py to VMUICON.BIN (48x32, shown on the
#                      real VMUs while no program runs); a ready VMUICON.BIN is copied
#   TEMPLATE*, README*, other files: skipped
# BKGND_FILE / FONT_FILE (.png or .PVR), when given, replace the folder's.
here=$(dirname "$0")
theme=$1; out=$2; bkgnd=$3; font=$4
mkdir -p "$out" || exit 1

convert() {     # convert SRC NAME
    src=$1; name=$2
    case "$name" in
        BKGND|MENU|CREDITS|SPLASH) mode=bg ;;
        FONT)         mode=font ;;
        *)            mode=icon ;;
    esac
    case "$src" in
        *.png|*.PNG) python3 "$here/png2pvr.py" $mode "$src" "$out/$name.PVR" || exit 1 ;;
        *)           cp "$src" "$out/$name.PVR" && echo "$out/$name.PVR: copied" ;;
    esac
}

if [ -n "$theme" ] && [ -d "$theme" ]; then
    for f in "$theme"/*; do
        [ -f "$f" ] || continue
        base=$(basename "$f")
        name=$(echo "${base%.*}" | tr 'a-z' 'A-Z')
        ext=$(echo "${base##*.}" | tr 'A-Z' 'a-z')
        case "$name" in TEMPLATE*|README*) continue ;; esac
        case "$ext" in
            ini) [ "$name" = THEME ] && cp "$f" "$out/THEME.INI" && echo "$out/THEME.INI: copied" ;;
            txt) [ "$name" = CREDITS ] && cp "$f" "$out/CREDITS.TXT" && echo "$out/CREDITS.TXT: copied" ;;
            pvr) convert "$f" "$name" ;;
            png) [ -f "$theme/$name.PVR" ] || [ -f "$theme/$name.pvr" ] || convert "$f" "$name" ;;
            bmp) [ "$name" = VMUICON ] && { python3 "$here/bmp2vmu.py" "$f" "$out/VMUICON.BIN" || exit 1; } ;;
            bin) [ "$name" = VMUICON ] && cp "$f" "$out/VMUICON.BIN" && echo "$out/VMUICON.BIN: copied" ;;
        esac
    done
fi
[ -n "$bkgnd" ] && convert "$bkgnd" BKGND
[ -n "$font" ] && convert "$font" FONT
exit 0
