#!/bin/sh
# Regenerace LVGL fontu InkScriptio Go z IBM Plex (SIL OFL 1.1, viz LICENSE-IBM-Plex.txt).
# Design system: .interface-design/system.md, sekce "InkScriptio Go" -> Type.
#
# Pouziti (z adresare components/ui/fonts):  ./gen_fonts.sh
# Potrebuje node + npm. Stahuje z npm: @ibm/plex-sans, @ibm/plex-mono, lv_font_conv
# (pevne verze nize), vse do docasneho adresare, ktery na konci smaze.
set -eu

SANS_VER=2.0.0
MONO_VER=2.5.0
CONV_VER=1.5.3

# Stejne rozsahy jako puvodni ui_font_text_14: ASCII, Latin-1, Latin Extended-A
# (cestina), pomlcky, typograficke uvozovky, vypustka.
TEXT_RANGE="0x20-0x7F,0xA0-0x17F,0x2013,0x2014,0x2018-0x201A,0x201C-0x201E,0x2026"

OUT=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

cd "$TMP"
npm pack -q "@ibm/plex-sans@$SANS_VER" "@ibm/plex-mono@$MONO_VER" >/dev/null
mkdir sans mono
tar xzf "ibm-plex-sans-$SANS_VER.tgz" -C sans
tar xzf "ibm-plex-mono-$MONO_VER.tgz" -C mono
npm init -y >/dev/null
npm i -q --no-audit --no-fund "lv_font_conv@$CONV_VER" >/dev/null
CONV="$TMP/node_modules/.bin/lv_font_conv"

# gen <font-path-relative-to-tmp> <size> <name> <range-option> <range>
gen() {
    src=$1; size=$2; name=$3; ropt=$4; range=$5
    "$CONV" --no-compress --no-prefilter --bpp 4 --size "$size" --font "$src" \
        "$ropt" "$range" --format lvgl --force-fast-kern-format \
        --lv-font-name "$name" -o "$TMP/$name.c"
    {
        printf '/* InkScriptio Go font - GENEROVANO skriptem gen_fonts.sh, NEEDITOVAT.\n'
        printf ' * Zdroj: %s (npm), licence SIL OFL 1.1 (LICENSE-IBM-Plex.txt).\n' \
            "$(echo "$src" | sed "s|^sans/package|@ibm/plex-sans@$SANS_VER|; s|^mono/package|@ibm/plex-mono@$MONO_VER|")"
        printf ' * Symboly LV_SYMBOL_* nejsou soucasti - fallback na lv_font_montserrat_14 (ui.c). */\n\n'
        # Opts radek: absolutni docasnou cestu nahradit relativni.
        # Komentare glyfu /* U+010D "c" */ -> /* U+010D */ (v kodu jen ASCII).
        sed -e "s|$TMP/||g" -e 's|^\(    /\* U+[0-9A-F]*\) ".*" \*/$|\1 */|' "$TMP/$name.c"
    } > "$OUT/$name.c"
    echo "  $name.c"
}

cd "$TMP"
echo "Generuji do $OUT:"
gen "sans/package/fonts/complete/woff/IBMPlexSans-Medium.woff"   14 go_font_text_14  -r "$TEXT_RANGE"
gen "sans/package/fonts/complete/woff/IBMPlexSans-SemiBold.woff" 18 go_font_title_18 -r "$TEXT_RANGE"
gen "mono/package/fonts/complete/woff/IBMPlexMono-Medium.woff"   14 go_font_mono_14  -r "0x20-0x7E"
gen "mono/package/fonts/complete/woff/IBMPlexMono-SemiBold.woff" 40 go_font_timer_40 --symbols "0123456789:"
cp "sans/package/LICENSE.txt" "$OUT/LICENSE-IBM-Plex.txt"
echo "Hotovo."
