// server_form - uprava /sdcard/server.txt z formulare portalu. Cista logika
// (bez ESP-IDF, host test). Radky, ktere formular nezna, zustanou beze zmeny.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "provider_cfg.h"

#define SERVER_TXT_MAX    2048
#define SERVER_LINE_MAX   254   // ctecka ma radek 256 B vcetne \n a NUL
#define SERVER_URL_MAX    127
#define SERVER_TOKEN_MAX  PROVIDER_TOKEN_MAX

typedef struct {
    provider_kind_t kind;
    char url[SERVER_URL_MAX + 1];
    char token[SERVER_TOKEN_MAX + 1];   // "" = pole nevyplneno
    bool allow_http;                    // plati jen pro OPENAI
} server_form_t;

typedef enum {
    SERVER_FORM_OK = 0,
    SERVER_FORM_NO_CHANGE,
    SERVER_FORM_BAD_URL,
    SERVER_FORM_BAD_TOKEN,
    SERVER_FORM_NEED_TOKEN,     // InkScriptio bez tokenu, nebo zmena adresy/sluzby
    SERVER_FORM_NOT_EDITABLE,
    SERVER_FORM_TOO_LONG,
    SERVER_FORM_NO_MEM,
} server_form_res_t;

// Soubor, kteremu editor rozumi stejne jako ctecka: bez NUL a BOM, radky
// <= SERVER_LINE_MAX vcetne CR, CR jen jako soucast CRLF.
bool server_form_editable(const char *in, size_t len);

// Novy obsah server.txt do out (vzdy ukonceny NUL), delka do *out_len. Meni jen
// klice provider, url, token a allow_insecure_http (vsechny jejich vyskyty).
// Prazdny token = ponechat ulozeny, ale JEN kdyz se nezmenila sluzba ani adresa:
// stary token se nikdy neposle na jiny server (inkscriptio -> NEED_TOKEN,
// openai -> token se smaze).
server_form_res_t server_form_apply(const char *in, size_t len, const server_form_t *f,
                                    char *out, size_t cap, size_t *out_len);
