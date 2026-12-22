#!/bin/bash
# Test tools/sd-presun.sh nad docasnou slozkou.
set -u
cd "$(dirname "$0")" || exit 1
SCRIPT="$PWD/../../tools/sd-presun.sh"
TMP=$(mktemp -d) || exit 1
trap 'rm -rf "$TMP"' EXIT
FAIL=0

fail() { echo "FAIL: $*"; FAIL=1; }
has()  { [ -f "$1" ] && [ "$(cat "$1")" = "$2" ] || fail "$1 nema obsah '$2'"; }
none() { [ ! -e "$1" ] || fail "$1 nema existovat"; }
# otisk vsech souboru (cesta + obsah)
snap() { (cd "$1" && find . -type f -exec cksum {} + | sort -k3); }
run()  { OUT=$(bash "$SCRIPT" "$@" 2>&1); RC=$?; }
code() { [ "$RC" = "$1" ] || fail "$2: kod $RC misto $1: $OUT"; }

# --- bezna karta (mezera v ceste jako u /Volumes/NO NAME) ---
C="$TMP/NO NAME"
mkdir "$C"
for f in rec_0052.wav rec_0052.txt rec_0054.wav rec_0054.job rec_0055.wav rec_0055.err \
         rec_0056.wav.part task_0037.wav task_0037.txt REC_0053.WAV \
         server.txt battery.csv fotka.wav rec_1.wav ._rec_0052.wav rec_0052.txt.tmp; do
    printf '%s' "obsah $f" > "$C/$f"
done
touch -t 202608101530 "$C/rec_0052.wav"
A=$(snap "$C")

run "$C"
code 0 "vypis"
[ "$A" = "$(snap "$C")" ] || fail "bez --proved se karta zmenila"
[ ! -d "$C/recordings" ] || fail "bez --proved vznikla slozka"
echo "$OUT" | grep -q 'rec_0052.wav -> recordings/' || fail "vypis bez rec_0052.wav: $OUT"
echo "$OUT" | grep -qi 'zaloh' || fail "chybi pripominka zalohy"

run "$C" --proved
code 0 "presun"
echo "$OUT" | grep -qi 'vysun' || fail "chybi pripominka vysunuti karty"
has "$C/recordings/rec_0052.wav" "obsah rec_0052.wav"
has "$C/recordings/rec_0056.wav.part" "obsah rec_0056.wav.part"
has "$C/recordings/REC_0053.WAV" "obsah REC_0053.WAV"
has "$C/recordings/task_0037.wav" "obsah task_0037.wav"
has "$C/transcripts/rec_0052.txt" "obsah rec_0052.txt"
has "$C/transcripts/task_0037.txt" "obsah task_0037.txt"
has "$C/system/rec_0054.job" "obsah rec_0054.job"
has "$C/system/rec_0055.err" "obsah rec_0055.err"
none "$C/rec_0052.wav"
none "$C/rec_0052.txt"
for f in server.txt battery.csv fotka.wav rec_1.wav ._rec_0052.wav rec_0052.txt.tmp; do
    has "$C/$f" "obsah $f"
done
[ "$(date -r "$C/recordings/rec_0052.wav" +%Y%m%d%H%M)" = 202608101530 ] || fail "cas souboru se zmenil"

A=$(snap "$C")
run "$C" --proved
code 0 "druhy beh"
[ "$A" = "$(snap "$C")" ] || fail "druhy beh neco zmenil"

# --- kolize: cela nahravka zustane, ostatni se presunou ---
D="$TMP/kolize"
mkdir -p "$D/transcripts"
printf cizi > "$D/transcripts/rec_0060.txt"
printf muj > "$D/rec_0060.txt"
printf zvuk > "$D/rec_0060.wav"
printf dalsi > "$D/rec_0061.wav"
run "$D" --proved
code 1 "kolize"
has "$D/transcripts/rec_0060.txt" cizi
has "$D/rec_0060.txt" muj
has "$D/rec_0060.wav" zvuk
none "$D/recordings/rec_0060.wav"
has "$D/recordings/rec_0061.wav" dalsi
echo "$OUT" | grep -q 'rec_0060' || fail "kolize neni ve vypisu"

# kolize jen s .inf nebo s jinou velikosti pismen
E="$TMP/kolize2"
mkdir -p "$E/system" "$E/recordings"
printf x > "$E/system/rec_0070.inf"
printf zvuk > "$E/rec_0070.wav"
printf x > "$E/recordings/REC_0071.WAV"
printf text > "$E/rec_0071.txt"
run "$E" --proved
code 1 "kolize s .inf"
has "$E/rec_0070.wav" zvuk
has "$E/rec_0071.txt" text

# --- slozka nejde zalozit: nic se nepresune ---
F="$TMP/blok"
mkdir "$F"
printf soubor > "$F/transcripts"
printf zvuk > "$F/rec_0001.wav"
run "$F" --proved
code 1 "blokovana slozka"
has "$F/rec_0001.wav" zvuk
has "$F/transcripts" soubor

# --- spatne pouziti ---
G="$TMP/neco"
mkdir "$G"
printf x > "$G/poznamky.txt"
run "$G" --proved; code 2 "neni karta"
run; code 2 "bez argumentu"
run "$TMP/neexistuje"; code 2 "neexistujici cesta"
run "$C" --smazat; code 2 "neznamy prepinac"

[ $FAIL = 0 ] && echo "sd_presun: all checks passed"
exit $FAIL
