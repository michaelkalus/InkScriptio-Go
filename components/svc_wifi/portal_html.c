#include "portal_html.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>   // strcasecmp, strncasecmp

size_t portal_html_escape(const char *src, char *dst, size_t cap)
{
    if (dst == NULL || cap == 0) {
        return 0;
    }
    size_t o = 0;
    if (src != NULL) {
        for (const char *p = src; *p != '\0'; p++) {
            const char *ent = NULL;
            switch (*p) {
            case '&':  ent = "&amp;";  break;
            case '<':  ent = "&lt;";   break;
            case '>':  ent = "&gt;";   break;
            case '"':  ent = "&quot;"; break;
            case '\'': ent = "&#39;";  break;
            default: break;
            }
            size_t n = (ent != NULL) ? strlen(ent) : 1;
            if (o + n >= cap) {   // nevejde se cele (+ NUL) -> konec
                break;
            }
            if (ent != NULL) {
                memcpy(dst + o, ent, n);
            } else {
                dst[o] = *p;
            }
            o += n;
        }
    }
    dst[o] = '\0';
    return o;
}

void portal_fmt_size(uint64_t bytes, char *dst, size_t cap)
{
    if (dst == NULL || cap == 0) {
        return;
    }
    if (bytes < 1024u) {
        snprintf(dst, cap, "%u B", (unsigned)bytes);
    } else if (bytes < 1024u * 1024u) {
        snprintf(dst, cap, "%u kB", (unsigned)(bytes / 1024u));
    } else {
        // desetiny MB bez floatu a bez preteceni (desetina se pocita ze zbytku)
        uint64_t whole = bytes >> 20;
        unsigned tenth = (unsigned)(((bytes & 0xFFFFFu) * 10u) >> 20);
        snprintf(dst, cap, "%llu.%u MB", (unsigned long long)whole, tenth);
    }
}

portal_kind_t portal_name_kind(const char *fname)
{
    if (fname == NULL) {
        return PORTAL_KIND_OTHER;
    }
    if (strncasecmp(fname, "rec_", 4) == 0) {
        return PORTAL_KIND_REC;
    }
    if (strncasecmp(fname, "task_", 5) == 0) {
        return PORTAL_KIND_TASK;
    }
    return PORTAL_KIND_OTHER;
}

bool portal_file_allowed(const char *fname)
{
    if (portal_name_kind(fname) == PORTAL_KIND_OTHER) {
        return false;
    }
    // /rec ma na jmeno 64 B buffer; ".." nema v jmenu co delat.
    if (strlen(fname) > 63 || strstr(fname, "..") != NULL) {
        return false;
    }
    for (const char *p = fname; *p != '\0'; p++) {
        char c = *p;
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) {
            return false;
        }
    }
    const char *ext = strrchr(fname, '.');
    if (ext == NULL) {
        return false;
    }
    return strcasecmp(ext, ".wav") == 0 ||
           strcasecmp(ext, ".txt") == 0 ||
           strcasecmp(ext, ".err") == 0;
}

// Tokeny = design system InkScriptio (.interface-design/system.md, sekce
// "InkScriptio Go" -> Device web portal): svetly rezim jako webova aplikace
// (stone + ink), tmavy jako tmavy pas webu. Bez webovych fontu (casto bez
// internetu), radius 4 px ovladace / 6 px karty, bez stinu.
const char portal_html_css[] =
    ":root{color-scheme:light dark;--bg:#fafaf9;--card:#fff;--fg:#1c1917;"
    "--mut:#78716c;--line:#e7e5e4;--ctl:#d6d3d1;--acc:#093c5b;--acch:#2a6489;"
    "--on:#fff;--ok:#15803d;--okb:#f0fdf4;--bad:#b91c1c;--badb:#fef2f2;"
    "--wait:#92400e;--waitb:#fffbeb}"
    "@media(prefers-color-scheme:dark){:root{--bg:#04131d;--card:#071f2f;"
    "--fg:#e3ebf0;--mut:#88abc4;--line:#21455d;--ctl:#2a6489;--acc:#b7cddd;"
    "--acch:#dce7ef;--on:#04131d;--ok:#4ade80;--okb:#052e16;--bad:#f87171;"
    "--badb:#450a0a;--wait:#fbbf24;--waitb:#451a03}}"
    "*{box-sizing:border-box}"
    "body{margin:0;background:var(--bg);color:var(--fg);"
    "font:15px/1.5 'IBM Plex Sans',system-ui,sans-serif}"
    "main{max-width:40rem;margin:0 auto;padding:1rem}"
    "h1{font-size:1.25rem;font-weight:600;margin:.5rem 0 1rem}"
    "a{color:var(--acc)}"
    ".card,ul.l li{background:var(--card);border:1px solid var(--line);"
    "border-radius:6px;padding:1rem;margin:0 0 1rem}"
    ".mut{color:var(--mut);font-size:.875rem}"
    "ul.l{list-style:none;margin:0 0 1rem;padding:0}"
    "ul.l li{padding:.75rem 1rem;margin:0 0 .5rem;display:flex;"
    "flex-wrap:wrap;align-items:center;gap:.25rem .75rem}"
    ".n{flex:1 1 12rem;min-width:0;overflow-wrap:anywhere}"
    ".n a{font-weight:600;text-decoration:none;color:var(--fg)}"
    ".b{font-size:.75rem;font-weight:500;padding:.1rem .6rem;"
    "border-radius:1rem;text-decoration:none;white-space:nowrap}"
    ".ok{color:var(--ok);background:var(--okb)}"
    ".bad{color:var(--bad);background:var(--badb)}"
    ".wait{color:var(--wait);background:var(--waitb)}"
    "summary{font-weight:600}"
    "label{display:block;margin:.75rem 0 .25rem}"
    "input:not([type=checkbox]){width:100%;height:2.25rem;font:inherit;"
    "padding:0 .75rem;border:1px solid var(--ctl);border-radius:4px;"
    "background:var(--card);color:var(--fg)}"
    "input{accent-color:var(--acc)}"
    "label.c{display:flex;align-items:center;gap:.5rem}"
    "button,.btn{display:inline-block;font:inherit;font-weight:600;"
    "margin-top:1rem;padding:.5rem .75rem;border:1px solid var(--acc);"
    "border-radius:4px;background:var(--acc);color:var(--on);"
    "text-decoration:none;cursor:pointer}"
    "button:hover,.btn:hover{background:var(--acch)}"
    ".q,button.sec{background:none;color:var(--fg);border-color:var(--ctl)}"
    "button.sec{color:var(--bad)}"
    "button.net{display:block;width:100%;margin:.35rem 0 0;text-align:left;"
    "background:var(--card);color:var(--fg);border-color:var(--line);"
    "font-weight:400;overflow-wrap:anywhere}"
    ".q:hover,button.sec:hover,button.net:hover{background:var(--bg)}"
    "button.net.on{box-shadow:inset 3px 0 0 var(--acc);font-weight:600}"
    "button.net.on::before{content:'\\2713\\a0';color:var(--acc)}"
    "h2{font-size:1rem;font-weight:600;margin:0 0 .5rem}"
    "form h2~h2{margin-top:1.5rem}";

int portal_dns_reply(const uint8_t *q, size_t qlen, const uint8_t ip[4],
                     uint8_t *out, size_t cap)
{
    // Hlavicka 12 B: jen bezny dotaz (QR=0, opcode 0) s prave jednou otazkou.
    if (q == NULL || out == NULL || ip == NULL || qlen < 12 + 5) {
        return -1;
    }
    if ((q[2] & 0xF8) != 0 || q[4] != 0 || q[5] != 1) {
        return -1;
    }
    // Jmeno: posloupnost labelu (delka 1-63 + data) ukoncena 0. Komprese
    // (0xC0) se v dotazu nevyskytuje -> odmitnout.
    size_t i = 12;
    while (i < qlen && q[i] != 0) {
        if (q[i] > 63) {
            return -1;
        }
        i += (size_t)q[i] + 1;
    }
    if (i + 5 > qlen) {          // 0 + QTYPE(2) + QCLASS(2)
        return -1;
    }
    size_t qend = i + 5;
    bool is_a = q[i + 1] == 0 && q[i + 2] == 1 && q[i + 3] == 0 && q[i + 4] == 1;
    size_t need = qend + (is_a ? 16 : 0);
    if (need > cap) {
        return -1;
    }
    memcpy(out, q, qend);
    out[2] = (uint8_t)(0x84 | (q[2] & 0x01));   // QR, AA, zachovat RD
    out[3] = 0x80;                              // RA, RCODE 0
    out[6] = 0; out[7] = (uint8_t)(is_a ? 1 : 0);   // ANCOUNT
    out[8] = out[9] = out[10] = out[11] = 0;        // NSCOUNT, ARCOUNT
    if (is_a) {
        static const uint8_t ans[12] = {
            0xC0, 0x0C,             // ukazatel na jmeno v otazce
            0x00, 0x01, 0x00, 0x01, // A, IN
            0x00, 0x00, 0x00, 0x0A, // TTL 10 s (po opusteni AP se nesmi drzet)
            0x00, 0x04,
        };
        memcpy(out + qend, ans, sizeof(ans));
        memcpy(out + qend + sizeof(ans), ip, 4);
    }
    return (int)need;
}
