#include "portal_page.h"
#include "portal_html.h"

#include <stdarg.h>
#include <string.h>

#include "esp_app_desc.h"
#include "i18n.h"
#include "lwip/sockets.h"

void page_send(page_t *p, const char *s)
{
    if (p->failed || s == NULL || s[0] == '\0') {
        return;   // prazdny kus by ukoncil chunked odpoved
    }
    if (httpd_resp_sendstr_chunk(p->req, s) != ESP_OK) {
        p->failed = true;
    }
}

void page_text(page_t *p, const char *s)
{
    // A part may split a UTF-8 character, the browser gets the bytes joined.
    char part[65], esc[64 * 6 + 1];
    size_t left = strlen(s);
    while (left > 0 && !p->failed) {
        size_t n = left < sizeof(part) - 1 ? left : sizeof(part) - 1;
        memcpy(part, s, n);
        part[n] = '\0';
        portal_html_escape(part, esc, sizeof(esc));
        page_send(p, esc);
        s += n;
        left -= n;
    }
}

void page_textf(page_t *p, const char *fmt, ...)
{
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    portal_vformat(text, sizeof(text), fmt, ap);
    va_end(ap);
    page_text(p, text);
}

void page_el(page_t *p, const char *open, const char *text, const char *close)
{
    page_send(p, open);
    page_text(p, text);
    page_send(p, close);
}

esp_err_t page_error(httpd_req_t *req, const char *status, const char *text)
{
    // Without the delay the text leaves before the connection closes.
    int on = 1, off = 0, fd = httpd_req_to_sockfd(req);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, text);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &off, sizeof(off));
    return ESP_FAIL;
}

void page_send_esc_n(page_t *p, const char *buf, size_t n)
{
    char esc[512];
    while (n > 0 && !p->failed) {
        size_t used = 0;
        portal_html_escape_n(buf, n, &used, esc, sizeof(esc));
        if (used == 0) {
            break;      // nenastane (cap je vetsi nez nejdelsi entita)
        }
        page_send(p, esc);
        buf += used;
        n -= used;
    }
}

static void head(page_t *p, httpd_req_t *req, const char *title)
{
    p->req = req;
    p->failed = false;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    page_send(p,
        "<!DOCTYPE html><html lang=");
    for (const char *c = i18n_code(i18n_current()); *c != '\0'; c++) {
        page_send(p, (char[2]){ *c == '_' ? '-' : *c, '\0' });      // pt_BR -> pt-BR
    }
    page_send(p, "><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<meta name=color-scheme content=light><title>");
    page_text(p, title);
    page_send(p, "</title><style>");
    page_send(p, portal_html_css);
    page_send(p, "</style></head><body><main>");
}

static void heading(page_t *p, const char *title)
{
    page_el(p, "<h1>", title, "</h1>");
}

void page_begin(page_t *p, httpd_req_t *req, const char *title)
{
    head(p, req, title);
    heading(p, title);
}

void page_begin_nav(page_t *p, httpd_req_t *req, const char *title, page_tab_t tab)
{
    head(p, req, title);
    bool rec = tab == PAGE_RECORDINGS;
    page_el(p, rec ? "<nav><b>InkScriptio Go</b><a class=on href=/recordings>"
                   : "<nav><b>InkScriptio Go</b><a href=/recordings>", _("Recordings"), "</a>");
    page_el(p, rec ? "<a href=/settings>" : "<a class=on href=/settings>", _("Settings"), "</a></nav>");
    heading(p, title);
}

esp_err_t page_end(page_t *p)
{
    // Odkaz na verejne repo InkScriptio (repo firmwaru je soukrome).
    page_send(p, "<footer class=mut>InkScriptio Go ");
    page_send(p, esp_app_get_description()->version);
    page_send(p, " &middot; <a href=\"https://github.com/michaelkalus/InkScriptio\">GitHub</a>"
                 "</footer></main></body></html>");
    if (p->failed) {
        return ESP_FAIL;
    }
    return httpd_resp_sendstr_chunk(p->req, NULL);
}
