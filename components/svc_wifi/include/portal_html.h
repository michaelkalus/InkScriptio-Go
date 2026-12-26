// portal_html - cista logika web portalu (bez ESP-IDF, host testovatelna):
// HTML escape, format velikosti, whitelist jmen souboru, sdileny stylesheet.
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    PORTAL_KIND_OTHER = 0,
    PORTAL_KIND_REC,    // rec_*  = schuzka
    PORTAL_KIND_TASK,   // task_* = ukol
} portal_kind_t;

// Escapuje & < > " ' do dst (cap vcetne NUL). Vzdy ukonci NUL (kdyz cap > 0),
// nikdy nezapise jen cast entity - co se nevejde cele, to se usekne.
// Vraci pocet zapsanych bajtu bez NUL.
size_t portal_html_escape(const char *src, char *dst, size_t cap);

// Totez pro usek dane delky: NUL a ridici znaky krome \n a \t nahradi mezerou.
// *used = kolik bajtu src se veslo (volajici pokracuje od nej), vraci delku dst.
size_t portal_html_escape_n(const char *src, size_t n, size_t *used, char *dst, size_t cap);

// Hodnota do odkazu (vse krome [A-Za-z0-9-_.~] jako %XX). Kdyz se nevejde cela,
// vraci 0 a prazdny retezec.
size_t portal_url_encode(const char *src, char *dst, size_t cap);

// vsnprintf that cuts a long result after a whole UTF-8 character. Returns the
// length of the result.
int portal_vformat(char *out, size_t cap, const char *fmt, va_list ap)
    __attribute__((format(printf, 3, 0)));

// "812 B", "45 kB", "3.4 MB". Vzdy ukonci NUL (kdyz cap > 0).
void portal_fmt_size(uint64_t bytes, char *dst, size_t cap);

// rec_ / task_ (case-insensitive), jinak OTHER.
portal_kind_t portal_name_kind(const char *fname);

// Portal smi servirovat jen nahravky/prepisy: prefix rec_/task_ + pripona
// .wav/.txt/.err (case-insensitive) a jen znaky [A-Za-z0-9_.-] (jmeno jde do
// href bez URL-encode). Chrani config tajemstvi pred stazenim (server.txt,
// wifi.txt, device.txt, tasks.txt) i markery syncu.
bool portal_file_allowed(const char *fname);

// Captive portal: odpoved DNS na dotaz q. Na dotaz typu A (trida IN) odpovi
// adresou ip, na ostatni typy (AAAA, HTTPS...) prazdnou odpovedi bez chyby.
// Vraci delku odpovedi v out, -1 kdyz dotaz neni platny bezny dotaz s jednou
// otazkou nebo se odpoved nevejde (pak se neodpovida).
int portal_dns_reply(const uint8_t *q, size_t qlen, const uint8_t ip[4],
                     uint8_t *out, size_t cap);

// Sdileny stylesheet (obsah <style>), svetly i tmavy rezim, bez externich zdroju.
extern const char portal_html_css[];
