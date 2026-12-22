// fs_replace - nahrada maleho souboru s obnovou po vypadku (jen POSIX, host test).
//
// FAT neumi atomicky prepsat soubor a ani rename neni atomicky (pri vypadku
// mohou dva zaznamy ukazovat na stejna data). Proto ZADNE prejmenovani ani
// mazani puvodniho souboru - jen "redo log":
//   1. novy obsah se zapise do "<path>.new" s hlavickou (delka + kontrolni
//      soucet) a fsync. Dokud neni .new cely, puvodni soubor je nedotceny.
//   2. obsah se prepise do path (truncate + zapis + fsync).
//   3. .new se smaze.
// Obnova po startu (fs_replace_recover): platny .new = zmena byla potvrzena ->
// krok 2 se zopakuje (je idempotentni) a .new se smaze; neuplny/poskozeny .new
// = zmena nebyla potvrzena -> smaze se a plati puvodni soubor.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define FS_READ_MISSING  (-1)   // soubor neexistuje (potvrzene ENOENT)
#define FS_READ_ERROR    (-2)   // chyba cteni, neni bezny soubor, nebo je vetsi nez cap-1

#define FS_REPLACE_MAX   4096   // nejvetsi obsah, ktery jde nahradit

typedef enum {
    FS_REPLACE_OK = 0,     // novy obsah je v path
    FS_REPLACE_FAILED,     // nic se nezmenilo (plati puvodni obsah)
    FS_REPLACE_PENDING,    // zmena je potvrzena v .new, ale prepis path selhal;
                           // dokonci ji fs_replace_recover (po restartu)
} fs_replace_result_t;

// Nacte cely soubor do buf (cap vcetne NUL, vzdy ukonci NUL). Vraci delku.
int fs_read_all(const char *path, char *buf, size_t cap);

// Nahradi obsah path. Nejdriv doresi pripadnou rozdelanou zmenu; kdyz to nejde,
// vraci FS_REPLACE_FAILED a nic nepise.
fs_replace_result_t fs_replace_commit(const char *path, const void *data, size_t len);

// Volat po pripojeni karty, pred prvnim ctenim path. false = rozdelana zmena
// zustala nedoresena (chyba uloziste) - obsahu path se neda verit.
bool fs_replace_recover(const char *path);
