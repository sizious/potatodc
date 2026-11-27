#!/bin/sh
# stage_theme.sh THEME_DIR OUT_DIR [MAIN_FILE] [FONT_FILE]
#
# Stages a PotatoDC theme directory into OUT_DIR (embedded romdisk theme directory);
# every staged file name is lowercase. Internal source folders (src/, for PSDs and
# project assets) are skipped:
#   theme.ini          Copied directly
#   about.txt          Copied directly (credits text)
#   name.pvr           Copied directly (lowercased)
#   name.png           Converted via png2pvr.py: main / menu / about / splash -> bg,
#                      font -> font, all others (btn_*, cursor, arrow_*) -> icon
#   bkgnd.png / .pvr   Staged as main (Manifest naming compatibility)
#   vmuicon.bmp        Converted via bmp2vmu.py to vmuicon.bin (48x32 icon for
#                      connected VMUs when idle); existing vmuicon.bin copied directly
#   template*, readme*, other files: Skipped
# Source names may be in any case. MAIN_FILE / FONT_FILE (.png or .pvr), if
# supplied, override the directory assets.
here=$(dirname "$0")
theme=$1; out=$2; main=$3; font=$4
mkdir -p "$out" || exit 1

convert() {     # convert SRC NAME
    src=$1; name=$2
    [ "$name" = bkgnd ] && name=main
    case "$name" in
        main|menu|about|splash) mode=bg ;;
        font)         mode=font ;;
        *)            mode=icon ;;
    esac
    case "$src" in
        *.png|*.PNG) python3 "$here/png2pvr.py" $mode "$src" "$out/$name.pvr" || exit 1 ;;
        *)           cp "$src" "$out/$name.pvr" && echo "$out/$name.pvr: copied" ;;
    esac
}

if [ -n "$theme" ] && [ -d "$theme" ]; then
    for f in "$theme"/*; do
        [ -f "$f" ] || continue
        dir=$(dirname "$f")
        base=$(basename "$f")
        name=$(echo "${base%.*}" | tr 'A-Z' 'a-z')
        ext=$(echo "${base##*.}" | tr 'A-Z' 'a-z')
        case "$name" in template*|readme*) continue ;; esac
        case "$ext" in
            ini) [ "$name" = theme ] && cp "$f" "$out/theme.ini" && echo "$out/theme.ini: copied" ;;
            txt) [ "$name" = about ] && cp "$f" "$out/about.txt" && echo "$out/about.txt: copied" ;;
            pvr) convert "$f" "$name" ;;
            png) ls "$dir" | tr 'A-Z' 'a-z' | grep -qx "$name.pvr" || convert "$f" "$name" ;;
            bmp) [ "$name" = vmuicon ] && { python3 "$here/bmp2vmu.py" "$f" "$out/vmuicon.bin" || exit 1; } ;;
            bin) [ "$name" = vmuicon ] && cp "$f" "$out/vmuicon.bin" && echo "$out/vmuicon.bin: copied" ;;
        esac
    done
fi
[ -n "$main" ] && convert "$main" main
[ -n "$font" ] && convert "$font" font
exit 0
