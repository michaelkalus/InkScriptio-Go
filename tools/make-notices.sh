#!/bin/sh
# Slozi THIRD-PARTY-NOTICES.txt podle tools/notices.list.
# Pouziti: IDF_PATH=... tools/make-notices.sh <vystup> [seznam]
# Chybejici nebo prazdny text licence = chyba a zadny vystup.
set -eu

[ $# -ge 1 ] || { echo "pouziti: $0 <vystup> [seznam]" >&2; exit 2; }
: "${IDF_PATH:?neni nastaveno IDF_PATH}"
gcc_bin=$(command -v xtensa-esp32s3-elf-gcc) || { echo "make-notices: chybi prekladac (export.sh)" >&2; exit 1; }
gcc_root=$(cd "$(dirname "$gcc_bin")/.." && pwd)
repo=$(cd "$(dirname "$0")/.." && pwd)
out=$1
list=${2:-$repo/tools/notices.list}
tmp=$(mktemp "$out.XXXXXX")
trap 'rm -f "$tmp"' EXIT

echo "Third-party software included in the InkScriptio Go firmware" > "$tmp"
count=0
while IFS='|' read -r name ref; do
    case $name in ''|'#'*) continue ;; esac
    range=
    case $ref in *'#'*) range=${ref#*#}; ref=${ref%%#*} ;; esac
    case $ref in
        idf:*)  file=$IDF_PATH/${ref#idf:} ;;
        gcc:*)  file=$gcc_root/${ref#gcc:} ;;
        repo:*) file=$repo/${ref#repo:} ;;
        *) echo "make-notices: $name: neznama predpona '$ref'" >&2; exit 1 ;;
    esac
    [ -s "$file" ] || { echo "make-notices: $name: chybi $ref" >&2; exit 1; }
    {
        printf '\n%s\n%s\n%s\n\n' "$(printf '=%.0s' $(seq 76))" "$name" "$(printf '=%.0s' $(seq 76))"
        if [ -n "$range" ]; then
            sed -n "${range}p" "$file"
        else
            cat "$file"
        fi
    } >> "$tmp"
    count=$((count + 1))
done < "$list"
[ "$count" -gt 0 ] || { echo "make-notices: prazdny seznam" >&2; exit 1; }
chmod 644 "$tmp"
mv "$tmp" "$out"
trap - EXIT
echo "make-notices: $count polozek"
