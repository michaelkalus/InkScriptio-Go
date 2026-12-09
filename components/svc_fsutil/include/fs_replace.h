// fs_replace - nahrada maleho souboru s obnovou po vypadku (jen POSIX, host test).
//
// FAT neumi atomicky prepsat existujici soubor (rename pres cil selze), takze
// "smaz stary + prejmenuj novy" ma okno, kdy soubor neexistuje. Tady se stary
// soubor nejdriv odlozi jako "<path>.bak" a po startu fs_replace_recover()
// dokonci nebo vrati rozdelanou vymenu:
//   1. zapis "<path>.new" (flush + fsync + close)
//   2. smaz stary "<path>.bak"
//   3. rename path -> path.bak      (jen kdyz path existuje)
//   4. rename path.new -> path
//   5. smaz path.bak
// Obnova: path existuje -> smaz zbytky (.new je nedokonceny zapis, .bak stary
// obsah). path chybi: .new + .bak -> vymena byla v kroku 3-4, .new je uplny ->
// dokonci; jen .bak -> vrat stary; jen .new -> nedokonceny prvni zapis -> smaz.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define FS_READ_MISSING  (-1)   // soubor neexistuje (potvrzene ENOENT)
#define FS_READ_ERROR    (-2)   // chyba cteni, neni bezny soubor, nebo je vetsi nez cap-1

// Nacte cely soubor do buf (cap vcetne NUL, vzdy ukonci NUL). Vraci delku.
int fs_read_all(const char *path, char *buf, size_t cap);

// Nahradi obsah path. false = nic se nezmenilo (puvodni soubor zustal).
bool fs_replace_commit(const char *path, const void *data, size_t len);

// Volat po pripojeni karty, pred prvnim ctenim path.
void fs_replace_recover(const char *path);
