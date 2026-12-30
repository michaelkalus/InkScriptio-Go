// portal_page - sdilena sablona stranek web portalu (svc_wifi, svc_portal).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

// Stranka se posila po kusech (chunked). Kdyz kus selze (klient zavrel
// spojeni), dalsi kusy se preskoci a handler vrati ESP_FAIL (httpd zavre socket).
typedef struct {
    httpd_req_t *req;
    bool failed;
} page_t;

typedef enum { PAGE_RECORDINGS, PAGE_SETTINGS } page_tab_t;

// The caller translates texts with _("..."), these functions escape them.
void page_begin(page_t *p, httpd_req_t *req, const char *title);
// Totez s navigaci Nahravky | Nastaveni (jen bezny rezim, ne rezim nastaveni).
void page_begin_nav(page_t *p, httpd_req_t *req, const char *title, page_tab_t tab);

void page_send(page_t *p, const char *s);           // HTML z kodu
void page_text(page_t *p, const char *s);           // any text, escaped
void page_textf(page_t *p, const char *fmt, ...) __attribute__((format(printf, 2, 3)));   // up to 511 B
// HTML from the code around one text.
void page_el(page_t *p, const char *open, const char *text, const char *close);
// Cizi text libovolne delky; NUL a ridici znaky krome \n a \t jako mezera.
void page_send_esc_n(page_t *p, const char *buf, size_t n);

esp_err_t page_end(page_t *p);

// Plain text instead of a page. Returns ESP_FAIL: the handler returns it and the
// connection closes, so a body nobody read does not block the server.
esp_err_t page_error(httpd_req_t *req, const char *status, const char *text);

#ifdef __cplusplus
}
#endif
