#!/bin/bash
# sd-presun.sh - jednorazovy presun starych nahravek z korene SD karty do slozek,
# se kterymi pracuje novy firmware. Spousti se v pocitaci (macOS, Linux).
#
#   tools/sd-presun.sh /Volumes/KARTA            jen vypise, co by udelal
#   tools/sd-presun.sh /Volumes/KARTA --proved   opravdu presune
#
#   recordings/   rec_NNNN.wav, task_NNNN.wav, nedokoncene .wav.part
#   transcripts/  .txt
#   system/       .job, .err
#
# Nic nemaze ani neprepisuje. Kdyz uz je ve slozkach kterykoli soubor stejne
# nahravky, zustane cela v koreni a vypise se. Ostatnich souboru se nedotkne.
# Kody: 0 = hotovo / neni co delat, 1 = neco se nepresunulo, 2 = spatne pouziti.
set -u
shopt -s nullglob nocasematch

usage() {
    echo "Pouziti: $0 <koren karty> [--proved]" >&2
    exit 2
}

[ $# -ge 1 ] && [ $# -le 2 ] || usage
ROOT=$1
DO=0
if [ $# -eq 2 ]; then
    [ "$2" = "--proved" ] || usage
    DO=1
fi
[ -d "$ROOT" ] || { echo "Slozka '$ROOT' neexistuje." >&2; exit 2; }
cd "$ROOT" || exit 2

NAME_RE='^((rec|task)_[0-9][0-9][0-9][0-9])(\.wav|\.wav\.part|\.txt|\.job|\.err)$'
ANY_RE='^((rec|task)_[0-9][0-9][0-9][0-9])\..+$'

# Soubory v koreni: "<nahravka malymi> <poradi> <slozka> <soubor>", serazene po
# nahravkach. Zvuk posledni: nahravka bez prepisu by se odeslala znovu.
# (Jmena vyhovujici NAME_RE nemaji mezery.)
FILES=$(for f in *; do
    [ -f "$f" ] && [[ $f =~ $NAME_RE ]] || continue
    base=${BASH_REMATCH[1]}
    case ${BASH_REMATCH[3]} in
        (.txt) spec="1 transcripts" ;;
        (.err) spec="2 system" ;;
        (.job) spec="3 system" ;;
        (.wav.part) spec="4 recordings" ;;
        (*) spec="5 recordings" ;;
    esac
    printf '%s %s %s\n' "$base" "$spec" "$f"
done | awk '{ $1 = tolower($1); print }' | sort)

if [ -z "$FILES" ]; then
    if [ -f server.txt ] || [ -f device.txt ] || [ -f wifi.txt ] || [ -d recordings ]; then
        echo "V koreni karty nejsou zadne stare nahravky, neni co presouvat."
        exit 0
    fi
    echo "'$ROOT' nevypada jako karta ze zarizeni." >&2
    exit 2
fi

echo "Nez neco presunes: zkopiruj si celou kartu do pocitace jako zalohu."
[ $DO = 1 ] || echo "Jen vypis, nic se nemeni. Presun spusti s --proved."
echo

# Nahravky, ktere uz ve slozkach nejaky soubor maji.
TAKEN=$(for d in recordings transcripts system; do
    for f in "$d"/*; do
        f=${f##*/}
        [[ $f =~ $ANY_RE ]] && printf '%s\n' "${BASH_REMATCH[1]}"
    done
done | tr 'A-Z' 'a-z' | sort -u)

if [ $DO = 1 ]; then
    for d in recordings transcripts system; do
        if ! mkdir -p "$d" 2>/dev/null; then
            echo "Slozku $d nejde zalozit, nic se nepresunulo." >&2
            exit 1
        fi
    done
fi

NL=$'\n'
moved=0
skipped=0
failed=0

# Presune jeden soubor. Neuspech = zdroj v koreni zustal.
move_one() {
    if [ $DO = 0 ]; then
        echo "  $1 -> $2/"
        return 0
    fi
    mv -n "$1" "$2/" 2>/dev/null
    if [ -e "$1" ] || [ ! -e "$2/$1" ]; then
        echo "  CHYBA: $1 se nepresunul" >&2
        return 1
    fi
    echo "  $1 -> $2/"
}

last=""
state=""   # ok | skip | fail - stav prave zpracovavane nahravky
count() {
    case $state in
        ok)   moved=$((moved + 1)) ;;
        skip) skipped=$((skipped + 1)) ;;
        fail) failed=$((failed + 1)) ;;
    esac
}
while read -r base _ dir f; do
    if [ "$base" != "$last" ]; then
        count
        last=$base
        state=ok
        case "$NL$TAKEN$NL" in
            *"$NL$base$NL"*)
                echo "  PRESKOCENO $base: ve slozkach uz je soubor se stejnym cislem"
                state=skip ;;
        esac
    fi
    # Po chybe se zbytek nahravky nechava v koreni.
    if [ $state = ok ]; then
        move_one "$f" "$dir" || state=fail
    fi
done <<< "$FILES"
count

echo
if [ $DO = 1 ]; then
    sync
    echo "Presunuto nahravek: $moved, preskoceno: $skipped, chyb: $failed"
    echo "Pred vyjmutim kartu v pocitaci vysun."
else
    echo "K presunu nahravek: $moved, preskoci se: $skipped"
fi
if [ $((skipped + failed)) -gt 0 ]; then
    echo "Preskocene porovnej rucne se zalohou (muze jit i o drive preruseny presun)."
    exit 1
fi
