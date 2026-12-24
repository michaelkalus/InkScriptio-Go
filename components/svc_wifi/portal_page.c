#include "portal_page.h"
#include "portal_html.h"
#include "esp_app_desc.h"

void page_send(page_t *p, const char *s)
{
    if (p->failed || s == NULL || s[0] == '\0') {
        return;   // prazdny kus by ukoncil chunked odpoved
    }
    if (httpd_resp_sendstr_chunk(p->req, s) != ESP_OK) {
        p->failed = true;
    }
}

// 32 B SSID -> max 192 B.
void page_send_esc(page_t *p, const char *s)
{
    char esc[200];
    portal_html_escape(s, esc, sizeof(esc));
    page_send(p, esc);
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
        "<!DOCTYPE html><html lang=cs><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<meta name=color-scheme content=light><title>");
    page_send(p, title);
    page_send(p, "</title><style>");
    page_send(p, portal_html_css);
    page_send(p, "</style></head><body><main>");
}

static void heading(page_t *p, const char *title)
{
    page_send(p, "<h1>");
    page_send(p, title);
    page_send(p, "</h1>");
}

void page_begin(page_t *p, httpd_req_t *req, const char *title)
{
    head(p, req, title);
    heading(p, title);
}

void page_begin_nav(page_t *p, httpd_req_t *req, const char *title, page_tab_t tab)
{
    head(p, req, title);
    page_send(p, tab == PAGE_RECORDINGS
        ? "<nav><b>InkScriptio Go</b><a class=on href=/recordings>Nahravky</a>"
          "<a href=/settings>Nastaveni</a></nav>"
        : "<nav><b>InkScriptio Go</b><a href=/recordings>Nahravky</a>"
          "<a class=on href=/settings>Nastaveni</a></nav>");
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
