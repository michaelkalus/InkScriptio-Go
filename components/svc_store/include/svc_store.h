// svc_store - soubory nahravek na SD karte (cesty, vypis, stav .inf, cislovani).
// Jedine misto, ktere vi, kde ktery soubor lezi. Nezavisi na svc_wifi, svc_jobs
// ani ui.
//
// Vypis a zjisteni existence jdou primo pres FatFs: VFS vrstva ESP-IDF ma
// posledni polozku readdir/stat spolecnou pro celou kartu, takze soubezne
// prochazeni dvou slozek by mohlo vratit udaje jineho souboru.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "store_inf.h"
#include "store_name.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char        name[24];   // jmeno na karte ("rec_0052.wav")
    store_id_t  id;
    store_ext_t ext;
    uint64_t    size;
    time_t      mtime;      // 0 = soubor nema platny cas
} store_ent_t;

// false = dal neprochazet
typedef bool (*store_scan_cb)(const store_ent_t *e, void *ctx);

// Zalozi chybejici slozky a zjisti nejvyssi cisla nahravek. Volat po pripojeni
// karty, pred zachranou nahravek, frontou a nahravanim. *root_files (smi byt
// NULL) = pocet souboru nahravek, ktere zustaly v koreni karty (zarizeni s nimi
// nepracuje, jen je zapocita do cislovani). false = karta nebo slozky nejsou v poradku.
bool svc_store_boot(int *root_files);

// Pocet souboru v koreni zjisteny pri startu.
int svc_store_root_files(void);

// Projde soubory s priponou `ext` v jeji slozce (jen platna jmena, poradi dle
// karty). false = slozku se nepodarilo cele precist.
bool svc_store_scan(store_ext_t ext, store_scan_cb cb, void *ctx);

// "rec_0052.txt" -> "/sdcard/transcripts/rec_0052.txt". false = neni to jmeno
// souboru nahravky (nebo se cesta nevejde; staci STORE_PATH_MAX).
bool svc_store_file_path(const char *fname, char *out, size_t cap);

// Totez pro jinou priponu tehoz zakladu: ("rec_0052.wav", STORE_TXT).
bool svc_store_sibling_path(const char *wav_name, store_ext_t ext, char *out, size_t cap);

typedef enum {
    STORE_ABSENT = 0,
    STORE_PRESENT,
    STORE_IO_ERROR,         // nevime - nic podle toho nerozhodovat
} store_state_t;

// path = cesta z funkci vyse.
store_state_t svc_store_state(const char *path);
// Totez podle jmena nahravky; neplatne jmeno = STORE_IO_ERROR.
store_state_t svc_store_sibling_state(const char *wav_name, store_ext_t ext);

// Nejvyssi cislo na karte ve vsech slozkach i v koreni: -1 = zadna nahravka,
// -2 = kartu nejde precist (nove cislo se pak nesmi pridelit).
int  svc_store_max_index(store_kind_t kind);
// Cislo bylo prideleno (soubor jeste nemusi existovat).
void svc_store_note_index(store_kind_t kind, int index);

// Hodnota klice z .inf. OK s prazdnym out = soubor je v poradku, klic v nem neni
// (nebo se nevejde). MISSING = .inf neni. BAD = poskozeny nebo necitelny.
store_inf_status_t svc_store_inf_get(const char *wav_name, const char *key,
                                     char *out, size_t cap);

// Nastavi n klicu jednim zapisem ({klic, hodnota}; hodnota NULL = odebrat).
// Chybejici .inf zalozi, poskozeny nikdy neprepise. false = nic se nezmenilo.
// Zasobnik: ~1,5 kB + VFS.
bool svc_store_inf_set(const char *wav_name, const char *const kv[][2], size_t n);

#ifdef __cplusplus
}
#endif
