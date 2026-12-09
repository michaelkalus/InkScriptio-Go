// json_stream - inkrementalni (po kusech krmeny) scanner JEDNOHO top-level
// JSON objektu pro odpoved pollu. Ciste C bez ESP-IDF (host-testovatelne jako
// http_err). Zadny malloc, pevna velikost stavu.
//
// Co dela:
//   - zachyti top-level "status" (string) do maleho bufferu,
//   - top-level "transcript" (string) dekoduje (vc. \uXXXX a surrogate paru)
//     a posila vysledne UTF-8 bajty pres callback po omezenych kusech,
//   - vsechny ostatni hodnoty (libovolneho typu, vnorene do hloubky
//     JSON_STREAM_MAX_DEPTH) jen preskoci a zvaliduje.
// Escape sekvence i \uXXXX mohou byt rozdelene pres libovolnou hranici kusu.
//
// Chovani okrajovych pripadu (zamerne):
//   - Neplatny surrogate (osamely high/low, high bez navazujiciho low) se
//     nahradi U+FFFD (EF BF BD) - neni to chyba parse. Duvod: prepis s jednim
//     vadnym znakem je lepsi nez nikdy nedokonceny job.
//   - Duplicitni top-level klic "status" nebo "transcript" = chyba
//     JSON_STREAM_ERR_DUP (transcript uz mohl byt odstreamovan, last-wins
//     neumime). Duplicity ostatnich klicu se nekontroluji.
//   - "status" delsi nez JSON_STREAM_STATUS_CAP-1 bajtu, obsahujici \u0000
//     nebo ne-string -> json_stream_status() vrati "" (neznamy stav).
//   - Callback smi kus UTF-8 sekvence rozdelit mezi dve volani (bajty se jen
//     spojuji do souboru).
//   - Cisla se validuji jen volne (znakova sada 0-9 + - . e E, prvni znak
//     '-' nebo cislice). Literaly true/false/null presne.
//   - Surove bajty >= 0x80 uvnitr stringu se predavaji beze zmeny (bez UTF-8
//     validace); ridici znaky < 0x20 v stringu = chyba syntaxe.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JSON_STREAM_STATUS_CAP  16    // vc. koncove NUL
#define JSON_STREAM_KEY_CAP     16    // top-level klic (delsi = "jiny" klic)
#define JSON_STREAM_OUT_CAP     256   // vystupni kus pro callback
#define JSON_STREAM_MAX_DEPTH   32    // vc. top-level objektu

typedef enum {
    JSON_STREAM_OK = 0,
    JSON_STREAM_ERR_SYNTAX,       // neplatny JSON / top-level neni objekt
    JSON_STREAM_ERR_DEPTH,        // vnoreni > JSON_STREAM_MAX_DEPTH
    JSON_STREAM_ERR_DUP,          // duplicitni top-level status/transcript
    JSON_STREAM_ERR_CB,           // callback vratil chybu
    JSON_STREAM_ERR_INCOMPLETE,   // finish: objekt neuzavren (useknuta data)
} json_stream_rc_t;

// Callback pro dekodovane bajty transcriptu. Vraci 0 = OK, jinak chyba
// (feed pak vrati JSON_STREAM_ERR_CB a scanner zustane v chybovem stavu).
typedef int (*json_stream_cb_t)(void *user, const char *buf, size_t n);

// Stav scanneru - pole jsou interni, cti je jen pres accessory nize.
typedef struct {
    json_stream_cb_t cb;
    void *user;
    const char *text_key;             // NULL = InkScriptio ("status" + "transcript")
    int state;
    int err;                          // json_stream_rc_t, lepivy
    int depth;
    char stack[JSON_STREAM_MAX_DEPTH];   // '{' nebo '['
    int tgt;                          // cil aktualniho stringu
    bool in_key;                      // aktualni string je klic
    int member;                       // posledni top-level klic (status/transcript/jiny)
    unsigned u_val;
    int u_cnt;
    unsigned pending_high;            // cekajici high surrogate (0 = zadny)
    const char *lit;
    int lit_idx;
    char key[JSON_STREAM_KEY_CAP];
    size_t key_len;
    bool key_over;
    char status[JSON_STREAM_STATUS_CAP];
    size_t status_len;
    bool status_bad;
    bool status_is_string;
    bool seen_status;
    bool seen_transcript;
    bool transcript_is_string;
    char out[JSON_STREAM_OUT_CAP];
    size_t out_len;
} json_stream_t;

// cb smi byt NULL (transcript se pak jen preskoci/zvaliduje).
void json_stream_init(json_stream_t *js, json_stream_cb_t cb, void *user);

// Varianta pro odpoved tvaru {"<text_key>": "..."} (OpenAI-kompatibilni API):
// text se bere z TOP-LEVEL klice text_key (max JSON_STREAM_KEY_CAP-1 znaku,
// ukazatel musi zustat platny), "status" nema zvlastni vyznam. Vnorene klice
// stejneho jmena (napr. segments[].text) se ignoruji. Vysledek se cte pres
// json_stream_has_transcript / json_stream_transcript_is_string.
void json_stream_init_text(json_stream_t *js, json_stream_cb_t cb, void *user,
                           const char *text_key);

// Zpracuje dalsi kus dat. Po prvni chybe vraci tutez chybu (lepiva).
json_stream_rc_t json_stream_feed(json_stream_t *js, const char *buf, size_t n);

// Konec dat. OK jen kdyz byl top-level objekt cisty uzavren a po nem
// nasledovaly jen bile znaky. Jinak chyba (INCOMPLETE pri useknuti).
json_stream_rc_t json_stream_finish(json_stream_t *js);

// Zachyceny top-level status ("" kdyz chybi / neni string / prilis dlouhy).
const char *json_stream_status(const json_stream_t *js);

// Byl top-level klic "transcript" pritomen (s jakoukoli hodnotou)?
bool json_stream_has_transcript(const json_stream_t *js);

// Byla hodnota "transcript" string (i prazdny "")? null/jiny typ -> false.
bool json_stream_transcript_is_string(const json_stream_t *js);

#ifdef __cplusplus
}
#endif
