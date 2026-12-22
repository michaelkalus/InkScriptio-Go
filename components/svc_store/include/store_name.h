// store_name - jedine misto, ktere zna jmena a umisteni souboru nahravky na SD.
// Ciste C bez ESP-IDF (host-testovatelne).
//
//   <root>/recordings/   rec_0052.wav, behem nahravani rec_0052.wav.part
//   <root>/transcripts/  rec_0052.txt
//   <root>/system/       rec_0052.inf, .job, .err
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    STORE_KIND_REC = 0,   // rec_NNNN  = schuzka
    STORE_KIND_TASK,      // task_NNNN = ukol
} store_kind_t;

typedef enum {
    STORE_WAV = 0,
    STORE_PART,           // .wav.part - nedokoncena nahravka
    STORE_TXT,
    STORE_INF,            // trvaly stav nahravky (store_inf.h)
    STORE_JOB,
    STORE_ERR,
    STORE_EXT_COUNT
} store_ext_t;

typedef struct {
    store_kind_t kind;
    int index;            // 0-9999
} store_id_t;

#define STORE_PATH_MAX 64

// Presne rec_NNNN / task_NNNN + znama pripona, bez ohledu na velikost pismen.
// Pri false se *id a *ext nemeni. Jmeno s cestou, .tmp ani .new neprojde.
bool store_name_parse(const char *fname, store_id_t *id, store_ext_t *ext);

// Slozka pro priponu ("recordings" | "transcripts" | "system"), NULL = neplatna.
const char *store_dir(store_ext_t ext);

// "/sdcard" -> "/sdcard/recordings/rec_0052.wav". Vraci delku bez NUL, -1 kdyz
// se nevejde do cap nebo je id/ext neplatne (obsah out pak nepouzivat).
int store_path(const char *root, store_id_t id, store_ext_t ext, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
