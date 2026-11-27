#!/bin/sh
# ---------------------------------------------------------------------------
#  tools/make_test_disc.sh [file.VMS|file.DCI|file.VMU]   (run from the repository root)
#
#  Builds build/testdisc/potatodc-ginsu.cdi: a minimal Ginsu disc
#  (GinBoot + GINSU.INI) configured with PotatoDC as its primary app in
#  standalone mode, with GinBoot embedded as the exit program. Exiting PotatoDC
#  displays GinBoot's splash screen, followed by PotatoDC again. Imports GinBoot,
#  IP.BIN, GINXFER.BIN, and SPLASH.PVR from the target menu disc.
#
#    MAKEOPTS="AUTOEXIT=20" tools/make_test_disc.sh cd_root/roms/PNA.VMS
#
#  EXTERNAL=1: program is not embedded. PotatoDC is copied as NAME.BIN adjacent
#  to the ROM (NAME.VMS + NAME.VMI, NAME.DCI or NAME.VMU) and discovered via
#  the Ginsu execution context.
#
#  ARGUMENT=1: program is not embedded either; one POTATODC.BIN is given the
#  program on its command line (Ginsu.Command = "\POTATODC\POTATODC.BIN NAME.VMS",
#  quoted: INI values stop at a space).
#
#  MENU_DISC and GINBOOT_BIN can be customized via environment variables.
# ---------------------------------------------------------------------------
MENU_DISC=${MENU_DISC:-/c/Katana/Projects/dreamagain-intro-collection/Manifest/disc}
GINBOOT_BIN=${GINBOOT_BIN:-/c/Katana/Projects/dreamagain-intro-collection/GinBoot/src/exe/GinBoot.bin}  # build GinBoot first
BINHACK64=${BINHACK64:-/opt/extra/binhack64/binhack64.exe}
MKDCDISC=${MKDCDISC:-/opt/extra/mkdcdisc/mkdcdisc.exe}
VMS=${1:-cd_root/roms/PNA.VMS}
OUT=build/testdisc

fail() { echo "make_test_disc: $*" >&2; exit 1; }

[ -f "$GINBOOT_BIN" ] || fail "$GINBOOT_BIN not found: build GinBoot first"
make clean > /dev/null                  # first: it removes build/, $OUT included
rm -rf "$OUT"
mkdir -p "$OUT/cd_root/POTATODC" || exit 1
cp "$GINBOOT_BIN" "$OUT/1ST_READ.BIN" || exit 1
for f in IP.BIN GINXFER.BIN SPLASH.PVR; do
    cp "$MENU_DISC/cd_root/$f" "$OUT/cd_root/" || fail "$MENU_DISC/cd_root/$f missing"
done

msinfo=$("$MKDCDISC" --print-msinfo --quiet) || fail "no MSINFO"
"$BINHACK64" binhack-boot "$OUT/1ST_READ.BIN" "$msinfo" || exit 1

# GinBoot as it is on this disc (binhacked with its MSINFO) is the exit
command=""
if [ -n "$ARGUMENT" ]; then
    base=$(basename "$VMS")
    name=$(echo "${base%.*}" | tr 'a-z' 'A-Z')
    ext=$(echo "${base##*.}" | tr 'a-z' 'A-Z')
    make EXITPROGRAM_EMBED="$OUT/1ST_READ.BIN" $MAKEOPTS bin || exit 1
    cp build/POTATODC.BIN "$OUT/cd_root/POTATODC/POTATODC.BIN" || exit 1
    cp "$VMS" "$OUT/cd_root/POTATODC/$name.$ext" || exit 1
    for e in VMI vmi; do
        [ -f "${VMS%.*}.$e" ] && cp "${VMS%.*}.$e" "$OUT/cd_root/POTATODC/$name.VMI"
    done
    command="\"\\POTATODC\\POTATODC.BIN $name.$ext\""     # quoted: INI values stop at a space
elif [ -n "$EXTERNAL" ]; then
    base=$(basename "$VMS")
    name=$(echo "${base%.*}" | tr 'a-z' 'A-Z')
    make EXITPROGRAM_EMBED="$OUT/1ST_READ.BIN" $MAKEOPTS bin || exit 1
    cp build/POTATODC.BIN "$OUT/cd_root/POTATODC/$name.BIN" || exit 1
    ext=$(echo "${base##*.}" | tr 'a-z' 'A-Z')
    cp "$VMS" "$OUT/cd_root/POTATODC/$name.$ext" || exit 1
    for e in VMI vmi; do
        [ -f "${VMS%.*}.$e" ] && cp "${VMS%.*}.$e" "$OUT/cd_root/POTATODC/$name.VMI"
    done
else
    name=POTATODC
    make VMS="$VMS" EXITPROGRAM_EMBED="$OUT/1ST_READ.BIN" $MAKEOPTS bin || exit 1
    cp build/POTATODC.BIN "$OUT/cd_root/POTATODC/POTATODC.BIN" || exit 1
fi
cat > "$OUT/cd_root/GINSU.INI" <<EOF
[GINSU]
Ginsu.FirstApp       = POTATODC
Ginsu.DefaultApp     = POTATODC
Ginsu.XferExecutable = \\GINXFER.BIN

[POTATODC]
Ginsu.Path           = \\POTATODC
Ginsu.Command        = ${command:-\\POTATODC\\$name.BIN}
EOF

"$MKDCDISC" --allow-overwrite --disable-data-track-padding \
    --output "$OUT/potatodc-ginsu.cdi" \
    --main-binary-scrambled "$OUT/1ST_READ.BIN" \
    --directory-contents "$OUT/cd_root" \
    --bootstrap "$OUT/cd_root/IP.BIN" \
    --volume-label POTATODC_TEST || exit 1
ls "$OUT/cd_root/POTATODC"
echo "Done: $OUT/potatodc-ginsu.cdi"
