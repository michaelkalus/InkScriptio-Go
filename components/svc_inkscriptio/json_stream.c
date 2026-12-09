#include "json_stream.h"

#include <string.h>

enum {
    ST_START = 0,   // pred top-level '{'
    ST_OBJ_FIRST,   // po '{': klic nebo '}'
    ST_OBJ_KEY,     // po ',' v objektu: klic
    ST_COLON,       // po klici: ':'
    ST_VALUE,       // ocekava hodnotu
    ST_ARR_FIRST,   // po '[': hodnota nebo ']'
    ST_AFTER,       // po hodnote: ',' / '}' / ']'
    ST_STR,         // uvnitr stringu
    ST_STR_ESC,     // po '\'
    ST_STR_U,       // uvnitr \uXXXX
    ST_LIT,         // true/false/null
    ST_NUM,         // cislo
    ST_DONE,        // top-level objekt uzavren
};

enum { TGT_SKIP = 0, TGT_KEY, TGT_STATUS, TGT_TRANSCRIPT };
enum { MEM_OTHER = 0, MEM_STATUS, MEM_TRANSCRIPT };

void json_stream_init(json_stream_t *js, json_stream_cb_t cb, void *user)
{
    memset(js, 0, sizeof(*js));
    js->cb = cb;
    js->user = user;
    js->state = ST_START;
    js->err = JSON_STREAM_OK;
}

void json_stream_init_text(json_stream_t *js, json_stream_cb_t cb, void *user,
                           const char *text_key)
{
    json_stream_init(js, cb, user);
    js->text_key = text_key;
}

static bool is_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static bool is_num_char(char c)
{
    return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' ||
           c == 'e' || c == 'E';
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int flush_out(json_stream_t *js)
{
    if (js->out_len == 0) {
        return JSON_STREAM_OK;
    }
    size_t n = js->out_len;
    js->out_len = 0;
    if (js->cb != NULL && js->cb(js->user, js->out, n) != 0) {
        return JSON_STREAM_ERR_CB;
    }
    return JSON_STREAM_OK;
}

// Jeden dekodovany bajt do aktualniho cile.
static int emit_byte(json_stream_t *js, unsigned char b)
{
    switch (js->tgt) {
    case TGT_KEY:
        if (js->key_len < sizeof(js->key)) {
            js->key[js->key_len++] = (char)b;
        } else {
            js->key_over = true;
        }
        break;
    case TGT_STATUS:
        if (b == 0 || js->status_len >= sizeof(js->status) - 1) {
            js->status_bad = true;
        } else {
            js->status[js->status_len++] = (char)b;
            js->status[js->status_len] = '\0';
        }
        break;
    case TGT_TRANSCRIPT:
        if (js->out_len == sizeof(js->out)) {
            int r = flush_out(js);
            if (r != JSON_STREAM_OK) {
                return r;
            }
        }
        js->out[js->out_len++] = (char)b;
        break;
    default:
        break;   // TGT_SKIP
    }
    return JSON_STREAM_OK;
}

// Kodovy bod -> UTF-8 (cp <= 0x10FFFF, surrogaty sem nechodi).
static int emit_cp(json_stream_t *js, unsigned cp)
{
    unsigned char b[4];
    int n;
    if (cp < 0x80) {
        b[0] = (unsigned char)cp;
        n = 1;
    } else if (cp < 0x800) {
        b[0] = (unsigned char)(0xC0 | (cp >> 6));
        b[1] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        b[0] = (unsigned char)(0xE0 | (cp >> 12));
        b[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        b[0] = (unsigned char)(0xF0 | (cp >> 18));
        b[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        b[3] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    for (int i = 0; i < n; i++) {
        int r = emit_byte(js, b[i]);
        if (r != JSON_STREAM_OK) {
            return r;
        }
    }
    return JSON_STREAM_OK;
}

// Osamely high surrogate (nenasledovan low) -> U+FFFD.
static int drop_pending_high(json_stream_t *js)
{
    if (js->pending_high == 0) {
        return JSON_STREAM_OK;
    }
    js->pending_high = 0;
    return emit_cp(js, 0xFFFD);
}

// Hotova hodnota -> dalsi stav dle hloubky.
static void value_end(json_stream_t *js)
{
    js->state = (js->depth == 0) ? ST_DONE : ST_AFTER;
}

static int push(json_stream_t *js, char kind)
{
    if (js->depth >= JSON_STREAM_MAX_DEPTH) {
        return JSON_STREAM_ERR_DEPTH;
    }
    js->stack[js->depth++] = kind;
    return JSON_STREAM_OK;
}

static void begin_string(json_stream_t *js, int tgt, bool in_key)
{
    js->tgt = tgt;
    js->in_key = in_key;
    js->pending_high = 0;
    if (in_key) {
        js->key_len = 0;
        js->key_over = false;
    }
    js->state = ST_STR;
}

static bool key_is(const json_stream_t *js, const char *name)
{
    size_t n = strlen(name);
    return !js->key_over && js->key_len == n && memcmp(js->key, name, n) == 0;
}

// Uzavirajici '"' stringu.
static int end_string(json_stream_t *js)
{
    int r = drop_pending_high(js);
    if (r != JSON_STREAM_OK) {
        return r;
    }
    if (js->in_key) {
        if (js->tgt == TGT_KEY) {   // top-level klic
            // Rezim s vlastnim klicem textu (text_key != NULL): "status" je obycejny
            // klic a text se bere z top-level klice text_key.
            if (js->text_key == NULL && key_is(js, "status")) {
                if (js->seen_status) {
                    return JSON_STREAM_ERR_DUP;
                }
                js->seen_status = true;
                js->member = MEM_STATUS;
            } else if (key_is(js, (js->text_key != NULL) ? js->text_key : "transcript")) {
                if (js->seen_transcript) {
                    return JSON_STREAM_ERR_DUP;
                }
                js->seen_transcript = true;
                js->member = MEM_TRANSCRIPT;
            } else {
                js->member = MEM_OTHER;
            }
        }
        js->in_key = false;
        js->tgt = TGT_SKIP;
        js->state = ST_COLON;
        return JSON_STREAM_OK;
    }
    if (js->tgt == TGT_TRANSCRIPT) {
        r = flush_out(js);
        if (r != JSON_STREAM_OK) {
            return r;
        }
    }
    js->tgt = TGT_SKIP;
    value_end(js);
    return JSON_STREAM_OK;
}

// Zacatek hodnoty (bile znaky uz preskocene).
static int begin_value(json_stream_t *js, char c)
{
    // Hodnota primo v top-level objektu (depth 1) patri poslednimu klici.
    int member = (js->depth == 1) ? js->member : MEM_OTHER;
    switch (c) {
    case '{':
        js->state = ST_OBJ_FIRST;
        return push(js, '{');
    case '[':
        js->state = ST_ARR_FIRST;
        return push(js, '[');
    case '"':
        if (member == MEM_STATUS) {
            js->status_is_string = true;
            begin_string(js, TGT_STATUS, false);
        } else if (member == MEM_TRANSCRIPT) {
            js->transcript_is_string = true;
            begin_string(js, TGT_TRANSCRIPT, false);
        } else {
            begin_string(js, TGT_SKIP, false);
        }
        return JSON_STREAM_OK;
    case 't':
        js->lit = "true";
        break;
    case 'f':
        js->lit = "false";
        break;
    case 'n':
        js->lit = "null";
        break;
    default:
        if (c == '-' || (c >= '0' && c <= '9')) {
            js->state = ST_NUM;
            return JSON_STREAM_OK;
        }
        return JSON_STREAM_ERR_SYNTAX;
    }
    js->lit_idx = 1;
    js->state = ST_LIT;
    return JSON_STREAM_OK;
}

static int simple_escape(char c, unsigned char *out)
{
    switch (c) {
    case '"':  *out = '"';  return 1;
    case '\\': *out = '\\'; return 1;
    case '/':  *out = '/';  return 1;
    case 'b':  *out = '\b'; return 1;
    case 'f':  *out = '\f'; return 1;
    case 'n':  *out = '\n'; return 1;
    case 'r':  *out = '\r'; return 1;
    case 't':  *out = '\t'; return 1;
    default:   return 0;
    }
}

// Hotovy \uXXXX (vc. skladani surrogate paru).
static int handle_u(json_stream_t *js, unsigned cp)
{
    if (js->pending_high != 0) {
        if (cp >= 0xDC00 && cp <= 0xDFFF) {
            unsigned full = 0x10000 + ((js->pending_high - 0xD800) << 10) + (cp - 0xDC00);
            js->pending_high = 0;
            return emit_cp(js, full);
        }
        int r = drop_pending_high(js);   // high bez low -> U+FFFD, cp zpracuj znovu
        if (r != JSON_STREAM_OK) {
            return r;
        }
    }
    if (cp >= 0xD800 && cp <= 0xDBFF) {
        js->pending_high = cp;
        return JSON_STREAM_OK;
    }
    if (cp >= 0xDC00 && cp <= 0xDFFF) {
        return emit_cp(js, 0xFFFD);   // osamely low surrogate
    }
    return emit_cp(js, cp);
}

// Jeden vstupni bajt. Nektere stavy bajt "vrati" ke znovuzpracovani (loop).
static int step(json_stream_t *js, char c)
{
    for (;;) {
        switch (js->state) {
        case ST_START:
            if (is_ws(c)) return JSON_STREAM_OK;
            if (c != '{') return JSON_STREAM_ERR_SYNTAX;
            js->state = ST_OBJ_FIRST;
            return push(js, '{');

        case ST_OBJ_FIRST:
        case ST_OBJ_KEY:
            if (is_ws(c)) return JSON_STREAM_OK;
            if (c == '}' && js->state == ST_OBJ_FIRST) {   // prazdny objekt
                js->depth--;
                value_end(js);
                return JSON_STREAM_OK;
            }
            if (c != '"') return JSON_STREAM_ERR_SYNTAX;
            begin_string(js, (js->depth == 1) ? TGT_KEY : TGT_SKIP, true);
            return JSON_STREAM_OK;

        case ST_COLON:
            if (is_ws(c)) return JSON_STREAM_OK;
            if (c != ':') return JSON_STREAM_ERR_SYNTAX;
            js->state = ST_VALUE;
            return JSON_STREAM_OK;

        case ST_ARR_FIRST:
            if (is_ws(c)) return JSON_STREAM_OK;
            if (c == ']') {
                js->depth--;
                value_end(js);
                return JSON_STREAM_OK;
            }
            js->state = ST_VALUE;
            continue;   // znovu jako hodnota

        case ST_VALUE:
            if (is_ws(c)) return JSON_STREAM_OK;
            return begin_value(js, c);

        case ST_AFTER: {
            if (is_ws(c)) return JSON_STREAM_OK;
            char top = js->stack[js->depth - 1];
            if (c == ',') {
                js->state = (top == '{') ? ST_OBJ_KEY : ST_VALUE;
                return JSON_STREAM_OK;
            }
            if ((c == '}' && top == '{') || (c == ']' && top == '[')) {
                js->depth--;
                value_end(js);
                return JSON_STREAM_OK;
            }
            return JSON_STREAM_ERR_SYNTAX;
        }

        case ST_STR:
            if (c == '\\') {
                js->state = ST_STR_ESC;
                return JSON_STREAM_OK;
            }
            if (c == '"') {
                return end_string(js);
            }
            if ((unsigned char)c < 0x20) {
                return JSON_STREAM_ERR_SYNTAX;
            }
            {
                int r = drop_pending_high(js);
                if (r != JSON_STREAM_OK) {
                    return r;
                }
            }
            return emit_byte(js, (unsigned char)c);

        case ST_STR_ESC: {
            if (c == 'u') {
                js->u_val = 0;
                js->u_cnt = 0;
                js->state = ST_STR_U;
                return JSON_STREAM_OK;
            }
            unsigned char b;
            if (!simple_escape(c, &b)) {
                return JSON_STREAM_ERR_SYNTAX;
            }
            int r = drop_pending_high(js);
            if (r != JSON_STREAM_OK) {
                return r;
            }
            js->state = ST_STR;
            return emit_byte(js, b);
        }

        case ST_STR_U: {
            int v = hex_val(c);
            if (v < 0) {
                return JSON_STREAM_ERR_SYNTAX;
            }
            js->u_val = (js->u_val << 4) | (unsigned)v;
            if (++js->u_cnt < 4) {
                return JSON_STREAM_OK;
            }
            js->state = ST_STR;
            return handle_u(js, js->u_val);
        }

        case ST_LIT:
            if (c != js->lit[js->lit_idx]) {
                return JSON_STREAM_ERR_SYNTAX;
            }
            if (js->lit[++js->lit_idx] == '\0') {
                value_end(js);
            }
            return JSON_STREAM_OK;

        case ST_NUM:
            if (is_num_char(c)) {
                return JSON_STREAM_OK;
            }
            value_end(js);   // cislo je vzdy uvnitr kontejneru -> ST_AFTER
            continue;        // oddelovac zpracuj znovu

        case ST_DONE:
            return is_ws(c) ? JSON_STREAM_OK : JSON_STREAM_ERR_SYNTAX;

        default:
            return JSON_STREAM_ERR_SYNTAX;
        }
    }
}

json_stream_rc_t json_stream_feed(json_stream_t *js, const char *buf, size_t n)
{
    if (js->err != JSON_STREAM_OK) {
        return (json_stream_rc_t)js->err;
    }
    for (size_t i = 0; i < n; i++) {
        int r = step(js, buf[i]);
        if (r != JSON_STREAM_OK) {
            js->err = r;
            return (json_stream_rc_t)r;
        }
    }
    return JSON_STREAM_OK;
}

json_stream_rc_t json_stream_finish(json_stream_t *js)
{
    if (js->err != JSON_STREAM_OK) {
        return (json_stream_rc_t)js->err;
    }
    if (js->state != ST_DONE) {
        js->err = JSON_STREAM_ERR_INCOMPLETE;
        return JSON_STREAM_ERR_INCOMPLETE;
    }
    return JSON_STREAM_OK;
}

const char *json_stream_status(const json_stream_t *js)
{
    if (!js->status_is_string || js->status_bad) {
        return "";
    }
    return js->status;
}

bool json_stream_has_transcript(const json_stream_t *js)
{
    return js->seen_transcript;
}

bool json_stream_transcript_is_string(const json_stream_t *js)
{
    return js->transcript_is_string;
}
