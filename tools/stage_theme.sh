#!/bin/sh
# stage_theme.sh THEME_DIR OUT_DIR [MAIN_FILE] [FONT_FILE]
#
# Stages a PotatoDC theme directory into OUT_DIR (embedded romdisk THEME directory);
# internal source folders (src/, for PSDs and project assets) are skipped:
#   THEME.INI          Copied directly
#   ABOUT.TXT          Copied directly (credits text)
#   NAME.PVR           Copied directly (uppercased)
#   NAME.png           Converted via png2pvr.py: MAIN / MENU / ABOUT / SPLASH -> bg,
#                      FONT -> font, all others (BTN_*, CURSOR, ARROW_*) -> icon
#   BKGND.png / .PVR   Staged as MAIN (Manifest naming compatibility)
#   VMUICON.bmp        Converted via bmp2vmu.py to VMUICON.BIN (48x32 icon for
#                      connected VMUs when idle); existing VMUICON.BIN copied directly
#   TEMPLATE*, README*, other files: Skipped
# MAIN_FILE / FONT_FILE (.png or .PVR), if supplied, override the directory assets.
here=$(dirname "$0")
theme=$1; out=$2; main=$3; font=$4
mkdir -p "$out" || exit 1

convert() {     # convert SRC NAME
    src=$1; name=$2
    [ "$name" = BKGND ] && name=MAIN
    case "$name" in
        MAIN|MENU|ABOUT|SPLASH) mode=bg ;;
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
        dir=$(dirname "$f")
        base=$(basename "$f")
        name=$(echo "${base%.*}" | tr 'a-z' 'A-Z')
        ext=$(echo "${base##*.}" | tr 'A-Z' 'a-z')
        case "$name" in TEMPLATE*|README*) continue ;; esac
        case "$ext" in
            ini) [ "$name" = THEME ] && cp "$f" "$out/THEME.INI" && echo "$out/THEME.INI: copied" ;;
            txt) [ "$name" = ABOUT ] && cp "$f" "$out/ABOUT.TXT" && echo "$out/ABOUT.TXT: copied" ;;
            pvr) convert "$f" "$name" ;;
            png) [ -f "$dir/$name.PVR" ] || [ -f "$dir/$name.pvr" ] || convert "$f" "$name" ;;
            bmp) [ "$name" = VMUICON ] && { python3 "$here/bmp2vmu.py" "$f" "$out/VMUICON.BIN" || exit 1; } ;;
            bin) [ "$name" = VMUICON ] && cp "$f" "$out/VMUICON.BIN" && echo "$out/VMUICON.BIN: copied" ;;
        esac
    done
fi
[ -n "$main" ] && convert "$main" MAIN
[ -n "$font" ] && convert "$font" FONT
exit 0
