#!/bin/bash
# Test tools/make-notices.sh bez ESP-IDF a bez prekladace.
set -u
TOOL="$(cd "$(dirname "$0")/../.." && pwd)/tools/make-notices.sh"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
unset IDF_PATH

fail() { echo "FAIL: $1"; exit 1; }

# ocekavana chyba: konec 1, duvod na stderr, zadny vystup ani zbytek po nem
rejects() {
    "$TOOL" "$T/out.txt" "$T/list" >/dev/null 2>"$T/err"
    [ $? -eq 1 ] || fail "$1: konec neni 1"
    grep -q "$2" "$T/err" || fail "$1: chybi duvod '$2'"
    [ -z "$(ls "$T" | grep '^out')" ] || fail "$1: zustal vystup"
}

echo 'LVGL fonts|repo:tools/licenses/lvgl-fonts.txt#1,3' > "$T/list"
"$TOOL" "$T/out.txt" "$T/list" >/dev/null || fail "platny seznam neprosel"
grep -q 'Montserrat' "$T/out.txt" || fail "chybi text licence"
rm "$T/out.txt"

echo 'LVGL fonts|repo:tools/licenses/lvgl-fonts.txt#90000,90001' > "$T/list"
rejects "rozsah za koncem souboru" "prazdny"

echo 'Nic|repo:tools/licenses/neni.txt' > "$T/list"
rejects "chybejici soubor" "chybi"

echo 'ESP-IDF|idf:LICENSE' > "$T/list"
rejects "bez IDF_PATH" "IDF_PATH"

echo "make_notices: all checks passed"
