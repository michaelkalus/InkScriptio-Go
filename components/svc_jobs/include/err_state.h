// err_state - ciste jadro strukturovaneho stavu .err (T3: .err neni terminalni
// marker, ale stav s classifikaci chyby + timestampem + origin_fp). Bez ESP-IDF
// zavislosti (host-testovatelne, jako job_index/job_sched).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Trida chyby, ktera vedla k .err. Persistuje se jako string (err_class_str),
// cislo je jen in-memory reprezentace.
typedef enum {
    ERR_CLASS_TRANSPORT = 0,
    ERR_CLASS_TLS,
    ERR_CLASS_4XX,
    ERR_CLASS_5XX,
    ERR_CLASS_WRITE,
    ERR_CLASS_SERVER,
    ERR_CLASS_DUPLICATE,   // neni chyba: nahravka uz na serveru je, prepis je na webu
} err_class_t;

// Nazev classy pro serializaci ("transport"|"tls"|"4xx"|"5xx"|"write"|"server"|
// "duplicate").
const char *err_class_str(err_class_t c);

// Rozpozna nazev classy zpet na err_class_t. Vraci true jen pro ROZPOZNANY
// retezec (jinak false a *out zustane nezmeneno) - neznama class se NESMI
// tise stat TRANSPORT (volajici musi rozeznat MALFORMED).
bool err_class_from_str(const char *s, err_class_t *out);

// Serializace do out ve tvaru:
//   class=<str>\nts=<ts>\nts_valid=<0|1>\nattempts=<n>\norigin_fp=<u32>\n
// Vraci delku (bez NUL), nebo -1 kdyz se nevesla do out_len.
int err_state_serialize(err_class_t cls, int64_t ts, bool ts_valid, int attempts,
                        uint32_t origin_fp, char *out, size_t out_len);

// Vysledek parsovani .err obsahu.
typedef enum {
    ERR_PARSE_STRUCTURED = 0,   // rozpoznana class + ciselne ts/attempts
    ERR_PARSE_LEGACY,           // stary plain-text .err (zadny znamy klic)
    ERR_PARSE_MALFORMED,        // ma nejaky klic, ale je poskozeny/nerozpoznany
} err_parse_result_t;

// Parsuje strukturovany (nebo legacy/malformed) obsah .err. Vzdy nastavi
// defaulty pred parsovanim: cls=ERR_CLASS_TRANSPORT, ts=0, ts_valid=false,
// attempts=0, origin_fp=0, has_origin=false. origin_fp/has_origin jsou
// NULL-safe (lze predat NULL, kdyz volajici nepotrebuje origin_fp).
//
// STRUCTURED = obsahuje "class=" s rozpoznanou class A "ts="/"attempts="
// ciselne (origin_fp je volitelny - jeho nepritomnost STRUCTURED nerozbiji).
// LEGACY = zadny z klicu class/ts/attempts/origin_fp neni pritomen (stary
// plain-text .err jako "[upload opakovane selhal]\n").
// MALFORMED = pritomen aspon jeden z klicu, ale class neni rozpoznana nebo
// ts/attempts nejsou ciselne.
err_parse_result_t err_state_parse(const char *buf, err_class_t *cls, int64_t *ts,
                                   bool *ts_valid, int *attempts, uint32_t *origin_fp,
                                   bool *has_origin);

// Rozhodnuti, co se .err ma stat pri dalsim projiti scheduleru.
typedef enum {
    ERR_DISPOSITION_PARKED = 0,   // necha .err jak je (napr. 4xx - vyzaduje zasah)
    ERR_DISPOSITION_COOLING,      // jeste neuplynul cooldown - necha .err
    ERR_DISPOSITION_RETRY,        // .err se ma zahodit a job se ma znovu zkusit
    ERR_DISPOSITION_ON_WEB,       // vyrizeno: prepis je jen na webu, uz neposilat
} err_disposition_t;

// Rozhodne disposition dle poradi pravidel:
//  (0) cls == ERR_CLASS_DUPLICATE -> ON_WEB (trvale jako .txt, i po zmene
//      konfigurace - jinak by se WAV posilal znovu, pripadne vznikl 2. prepis)
//  (1) has_origin && origin_fp != current_fp -> RETRY (zmena konfigurace serveru)
//  (2) cls == ERR_CLASS_4XX -> PARKED
//  (3) !ts_valid || !now_valid || now < ts -> RETRY (neduveryhodny cas,
//      konzervativne nezamykat navzdy)
//  (4) now - ts >= cooldown_s -> RETRY, jinak COOLING
// Vsechny casove vypocty v int64_t.
err_disposition_t err_disposition(err_class_t cls, int64_t ts, bool ts_valid,
                                  uint32_t origin_fp, bool has_origin,
                                  int64_t now, bool now_valid, int64_t cooldown_s,
                                  uint32_t current_fp);

#ifdef __cplusplus
}
#endif
