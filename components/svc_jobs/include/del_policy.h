// del_policy - co smi portal u nahravky smazat, kdy varovat a v jakem poradi
// soubory mazat. Ciste C bez ESP-IDF (host-testovatelne).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "job_view.h"
#include "store_name.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DEL_ALL = 1,
    DEL_WAV = 2,
    DEL_TXT = 4,
} del_what_t;

typedef struct {
    bool wav, txt;
    bool io_error;             // neco z karty neslo precist, vcetne .err a .inf
    bool inf_bad;              // .inf precteny, ale poskozeny
    bool leftover;             // .wav.part nebo .tmp vedle nahravky (svc_store_leftover)
    bool busy;                 // nahrava se cokoli / fronta pracuje na teto nahravce
    bool no_server;            // zarizeni nema funkcni nastaveni serveru
    bool openai;               // prepis je z OpenAI: InkScriptio kopii nema
    job_ui_state_t state;
    uint32_t wav_size, txt_size;
    uint32_t wav_time, txt_time;   // 0 = bez casu
} del_view_t;

// Maska del_what_t, 0 = ted nejde smazat nic. Nahravka, ktera na prepis teprve
// ceka, smazat nejde (krome zarizeni bez serveru, kde by cekala navzdy).
unsigned del_allowed(const del_view_t *v);

// true = na karte neni zvuk i neprazdny prepis zaroven, takze se muze smazat
// posledni pouzitelna kopie.
bool del_needs_warning(const del_view_t *v);

// Otisk toho, co stranka ukazala (bez busy). boot_nonce = nahodne cislo startu:
// formular z doby pred restartem nebo vymenou karty nikdy neprojde.
uint32_t del_stamp(const del_view_t *v, store_id_t id, uint32_t boot_nonce);

// Poradi mazani, vraci pocet (0 = neplatna volba). WAV je prvni: po vypadku
// uprostred zustane nanejvys prepis bez zvuku a nahravka se znovu neposle.
int del_order(del_what_t what, store_ext_t out[5]);

#ifdef __cplusplus
}
#endif
