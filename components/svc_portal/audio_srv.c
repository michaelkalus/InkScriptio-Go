#include "audio_srv.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/md.h"

#include "formenc.h"
#include "i18n.h"
#include "http_range.h"
#include "rec_ticket.h"
#include "svc_portal.h"
#include "svc_store.h"
#include "svc_wifi.h"

static const char *TAG = "audio_srv";

#define AUDIO_PORT       8080
#define MIN_HEAP         (16 * 1024)     // internal memory needed to start the server
#define MIN_DMA_BLOCK    (6 * 1024)      // a recording must still be able to start
#define BUF_BYTES        (16 * 1024)
#define PART_MAX         (1024 * 1024)   // playback goes in short parts, others get their turn
#define SEEK_STEP        (8 * 1024 * 1024)   // FatFs holds the card for the whole step
#define STALL_MS         10000           // client that stopped reading
#define WAIT_MS          20
#define MEM_WAIT_MS      3000    // an upload takes internal memory only for moments
#define PLAY_VALID_S     (6 * 3600)
#define DOWNLOAD_VALID_S 3600
#define RANGE_HDR_MAX    64
#define QUERY_MAX        128

static svc_portal_media_gate_t s_gate;
static volatile bool s_ready;
static uint8_t *s_buf;
static uint8_t  s_key[32];

// Running download: written by the audio task, read and stopped by the portal.
static portMUX_TYPE s_dl_lock = portMUX_INITIALIZER_UNLOCKED;
static char s_dl_wav[16];       // empty = none
static int  s_dl_pct;
static bool s_dl_stop;
static uint32_t s_dl_id;       // changes with every download

typedef struct {
    const char *wav;
    bool download;
    bool whole;         // long transfer: shown on the page, can be stopped there
    int  sock;
    int  file;
    uint32_t start, len;
    uint32_t sent;
    int  seek_ms, step_ms, read_ms;     // whole seek, longest step, longest read
} xfer_t;

void svc_portal_set_media_gate(const svc_portal_media_gate_t *gate)
{
    s_gate = *gate;
}

static int ms_since(int64_t t0)
{
    return (int)((esp_timer_get_time() - t0) / 1000);
}

// ---------------- Signature ----------------

static uint32_t uptime_s(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000);
}

static bool mac(const char *msg, uint8_t out[32])
{
    return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), s_key, sizeof(s_key),
                           (const unsigned char *)msg, strlen(msg), out) == 0;
}

static bool client_ip(httpd_req_t *req, uint32_t *ip)
{
    struct sockaddr_storage a;
    socklen_t l = sizeof(a);
    int fd = httpd_req_to_sockfd(req);
    if (fd < 0 || getpeername(fd, (struct sockaddr *)&a, &l) != 0) {
        return false;
    }
    if (a.ss_family == AF_INET) {
        *ip = ntohl(((struct sockaddr_in *)&a)->sin_addr.s_addr);
        return true;
    }
#if CONFIG_LWIP_IPV6
    const struct in6_addr *v6 = &((struct sockaddr_in6 *)&a)->sin6_addr;
    if (a.ss_family == AF_INET6 && IN6_IS_ADDR_V4MAPPED(v6)) {
        uint32_t v4;
        memcpy(&v4, &v6->s6_addr[12], sizeof(v4));
        *ip = ntohl(v4);
        return true;
    }
#endif
    return false;
}

bool audio_srv_url(httpd_req_t *req, const char *wav, bool download, char *out, size_t cap)
{
    ticket_scope_t sc = { .wav = wav, .download = download };
    char ip[16], k[REC_TICKET_MAX];
    uint32_t until = uptime_s() + (download ? DOWNLOAD_VALID_S : PLAY_VALID_S);
    if (!s_ready || !client_ip(req, &sc.ip) || svc_wifi_get_ip(ip, sizeof(ip)) != ESP_OK ||
        !rec_ticket_make(&sc, until, mac, k)) {
        return false;
    }
    int n = snprintf(out, cap, "http://%s:%d/a?f=%s&k=%s%s", ip, AUDIO_PORT, wav, k,
                     download ? "&d=1" : "");
    return n > 0 && n < (int)cap;
}

// ---------------- Running download ----------------

static void dl_set(const char *wav)
{
    portENTER_CRITICAL(&s_dl_lock);
    strlcpy(s_dl_wav, wav, sizeof(s_dl_wav));
    s_dl_pct = 0;
    s_dl_stop = false;
    s_dl_id++;
    portEXIT_CRITICAL(&s_dl_lock);
}

static bool dl_progress(int pct)
{
    portENTER_CRITICAL(&s_dl_lock);
    s_dl_pct = pct;
    bool go_on = !s_dl_stop;
    portEXIT_CRITICAL(&s_dl_lock);
    return go_on;
}

bool audio_srv_download(char wav[16], int *pct, uint32_t *id)
{
    portENTER_CRITICAL(&s_dl_lock);
    strlcpy(wav, s_dl_wav, 16);
    *pct = s_dl_pct;
    *id = s_dl_id;
    portEXIT_CRITICAL(&s_dl_lock);
    return wav[0] != '\0';
}

void audio_srv_stop_download(uint32_t id)
{
    portENTER_CRITICAL(&s_dl_lock);
    s_dl_stop = s_dl_stop || id == s_dl_id;     // an old page must not stop a newer one
    portEXIT_CRITICAL(&s_dl_lock);
}

// ---------------- Transfer ----------------

// NULL = the transfer may go on. Asked before every access to the card.
static const char *stop_reason(const xfer_t *x)
{
    if (!s_gate.allowed()) {
        return "recording, sleep or restart";
    }
    if (!svc_store_card_ok()) {
        return "card lost";
    }
    if (svc_store_use_wanted(x->wav)) {
        return "delete";
    }
    if (x->whole && !dl_progress((int)((uint64_t)x->sent * 100 / x->len))) {
        return "stopped from the page";
    }
    return NULL;
}

static const char *seek_to_start(xfer_t *x)
{
    int64_t t0 = esp_timer_get_time();
    for (uint32_t pos = 0; pos < x->start;) {
        const char *why = stop_reason(x);
        if (why != NULL) {
            return why;
        }
        pos = x->start - pos > SEEK_STEP ? pos + SEEK_STEP : x->start;
        int64_t t = esp_timer_get_time();
        if (lseek(x->file, (off_t)pos, SEEK_SET) != (off_t)pos) {
            return "seek failed";
        }
        int ms = ms_since(t);
        x->step_ms = ms > x->step_ms ? ms : x->step_ms;
    }
    x->seek_ms = ms_since(t0);
    return NULL;
}

// Sends x->len bytes. NULL = all sent, otherwise why the transfer ended early.
static const char *send_body(xfer_t *x)
{
    const char *why = seek_to_start(x);
    int64_t progress = esp_timer_get_time();
    while (why == NULL && x->sent < x->len) {
        why = stop_reason(x);
        if (why != NULL) {
            break;
        }
        uint32_t left = x->len - x->sent;
        size_t want = left < BUF_BYTES ? left : BUF_BYTES;
        int64_t t = esp_timer_get_time();
        ssize_t got = read(x->file, s_buf, want);
        int ms = ms_since(t);
        x->read_ms = ms > x->read_ms ? ms : x->read_ms;
        if (got != (ssize_t)want) {
            return "short read";
        }
        for (size_t off = 0; off < want;) {
            ssize_t n = send(x->sock, s_buf + off, want - off, MSG_DONTWAIT);
            if (n > 0) {
                off += (size_t)n;
                x->sent += (uint32_t)n;
                progress = esp_timer_get_time();
                svc_wifi_portal_used();
                continue;
            }
            if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                return "client gone";
            }
            if (ms_since(progress) > STALL_MS) {
                return "client does not read";
            }
            vTaskDelay(pdMS_TO_TICKS(WAIT_MS));
            why = stop_reason(x);
            if (why != NULL) {
                return why;
            }
        }
    }
    return why;
}

// ---------------- Request ----------------

static esp_err_t refuse(httpd_req_t *req, const char *status, const char *text)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    // NULL sends the length only: HEAD must never have a body
    return httpd_resp_send(req, req->method == HTTP_HEAD ? NULL : text, (ssize_t)strlen(text));
}

static bool header_get(httpd_req_t *req, const char *name, char *buf, size_t cap)
{
    size_t n = httpd_req_get_hdr_value_len(req, name);
    return n > 0 && n < cap && httpd_req_get_hdr_value_str(req, name, buf, cap) == ESP_OK;
}

// Everything between opening and closing the file.
static esp_err_t answer(httpd_req_t *req, xfer_t *x)
{
    struct stat st;
    if (fstat(x->file, &st) != 0) {
        return refuse(req, "503 Service Unavailable", _("The SD card is not available."));
    }
    const uint32_t size = (uint32_t)st.st_size;
    char hdr[RANGE_HDR_MAX + 1], range[48], disp[48];
    bool one = httpd_req_get_hdr_value_len(req, "If-Range") == 0 &&
               header_get(req, "Range", hdr, sizeof(hdr));
    range_res_t r = http_range_parse(one ? hdr : NULL, size, &x->start, &x->len);

    httpd_resp_set_hdr(req, "Accept-Ranges", "bytes");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    if (r == RANGE_BAD) {
        snprintf(range, sizeof(range), "bytes */%lu", (unsigned long)size);
        httpd_resp_set_hdr(req, "Content-Range", range);
        return refuse(req, "416 Range Not Satisfiable", "");
    }
    if (r == RANGE_PART) {
        if (!x->download && x->len > PART_MAX) {
            x->len = PART_MAX;
        }
        snprintf(range, sizeof(range), "bytes %lu-%lu/%lu", (unsigned long)x->start,
                 (unsigned long)(x->start + x->len - 1), (unsigned long)size);
        httpd_resp_set_hdr(req, "Content-Range", range);
        httpd_resp_set_status(req, "206 Partial Content");
    }
    if (x->download) {
        snprintf(disp, sizeof(disp), "attachment; filename=\"%s\"", x->wav);
        httpd_resp_set_hdr(req, "Content-Disposition", disp);
    }
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "audio/wav");

    int64_t t0 = esp_timer_get_time();
    esp_err_t err = httpd_resp_send(req, NULL, (ssize_t)x->len);    // headers only
    if (err != ESP_OK || req->method == HTTP_HEAD || x->len == 0) {
        return err;
    }
    x->sock = httpd_req_to_sockfd(req);
    // The player menu of some browsers saves the whole file by the play link.
    x->whole = x->download || r != RANGE_PART;
    if (x->whole) {
        dl_set(x->wav);
    }
    svc_wifi_set_audio_throughput(true);
    const char *why = send_body(x);
    svc_wifi_set_audio_throughput(false);
    if (x->whole) {
        dl_set("");
    }
    ESP_LOGI(TAG, "%s %s %lu+%lu: sent %lu in %d ms, %s; seek %d ms (step %d), read %d ms, "
             "stack %u, dma %u", x->wav, x->download ? "download" : "play",
             (unsigned long)x->start, (unsigned long)x->len, (unsigned long)x->sent, ms_since(t0),
             why ? why : "done", x->seek_ms, x->step_ms, x->read_ms,
             (unsigned)uxTaskGetStackHighWaterMark(NULL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    // The promised length was not sent: closing the connection is the only way
    // to tell the browser that the file is not complete.
    return why == NULL ? ESP_OK : ESP_FAIL;
}

// Every part of a playback asks again and a refusal would end it, so wait first.
static bool memory_ready(void)
{
    int64_t t0 = esp_timer_get_time();
    while (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) < MIN_DMA_BLOCK) {
        if (ms_since(t0) > MEM_WAIT_MS) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(WAIT_MS));
    }
    return true;
}

static esp_err_t audio_handler(httpd_req_t *req)
{
    if (req->method != HTTP_GET && req->method != HTTP_HEAD) {
        refuse(req, "405 Method Not Allowed", "");
        return ESP_FAIL;        // the body was not read
    }
    char q[QUERY_MAX], f[24], k[REC_TICKET_MAX], d[4], wav[16];
    store_id_t id;
    store_ext_t ext;
    size_t n = httpd_req_get_url_query_len(req);
    ticket_scope_t sc = { .wav = wav };
    bool ok = n > 0 && n < sizeof(q) && httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
              form_valid(q, n) && form_field(q, n, "f", f, sizeof(f)) > 0 &&
              form_field(q, n, "k", k, sizeof(k)) > 0 &&
              store_name_parse(f, &id, &ext) && ext == STORE_WAV;
    if (ok) {
        snprintf(wav, sizeof(wav), "%s_%04d.wav", id.kind == STORE_KIND_TASK ? "task" : "rec",
                 id.index % 10000);
        sc.download = form_field(q, n, "d", d, sizeof(d)) > 0;
        ok = strcmp(f, wav) == 0 && client_ip(req, &sc.ip) &&
             rec_ticket_ok(k, &sc, uptime_s(), mac);
    }
    if (!ok) {
        refuse(req, "403 Forbidden", _("The link is no longer valid. Open the page of the recording again."));
        // never wait for a body: a slow one would block playback for everybody
        return req->content_len > 0 ? ESP_FAIL : ESP_OK;
    }
    if (!memory_ready()) {
        ESP_LOGW(TAG, "not enough memory for a transfer");
        return refuse(req, "503 Service Unavailable", _("Not enough memory, try again."));
    }
    // begin() decides and marks the transfer as running in one step, so sleep and
    // restart either refuse it here or wait for end().
    if (!s_gate.begin()) {
        return refuse(req, "503 Service Unavailable",
                      _("The device is recording, going to sleep or restarting. Try again later."));
    }
    esp_err_t err;
    char path[STORE_PATH_MAX];
    if (!svc_store_card_ok() || !svc_store_file_path(wav, path, sizeof(path))) {
        err = refuse(req, "503 Service Unavailable", _("The SD card is not available."));
    } else if (!svc_store_use_begin(wav)) {
        err = refuse(req, "503 Service Unavailable", _("The recording is just being deleted."));
    } else {
        xfer_t x = { .wav = wav, .download = sc.download };
        x.file = open(path, O_RDONLY);
        if (x.file < 0) {
            err = refuse(req, "404 Not Found", _("This recording is no longer in the device."));
        } else {
            err = answer(req, &x);
            close(x.file);
        }
        svc_store_use_end(wav);
    }
    s_gate.end();
    return err;
}

// ---------------- Start ----------------

// Refuses everything until the registration is confirmed: when it runs out of
// memory, ESP-IDF leaves an invalid pointer in its table and the server can be
// neither used nor stopped (httpd_uri.c, httpd_register_uri_handler).
static bool match(const char *ref, const char *uri, size_t len)
{
    (void)ref;
    return s_ready && len == 2 && memcmp(uri, "/a", 2) == 0;
}

void audio_srv_start(void)
{
    if (s_buf != NULL || s_gate.begin == NULL) {
        return;
    }
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < MIN_HEAP) {
        ESP_LOGE(TAG, "not enough memory, the portal runs without a player");
        return;
    }
    s_buf = heap_caps_malloc(BUF_BYTES, MALLOC_CAP_SPIRAM);
    if (s_buf == NULL) {
        ESP_LOGE(TAG, "no buffer, the portal runs without a player");
        return;
    }
    esp_fill_random(s_key, sizeof(s_key));      // WiFi is running, so the entropy is real
    // The library logs unknown URIs as a warning, with the signature in them.
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = AUDIO_PORT;
    cfg.ctrl_port = ESP_HTTPD_DEF_CTRL_PORT + 1;
    cfg.task_priority = 2;                      // below status (3) and rec (4)
    cfg.stack_size = 6144;
    cfg.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    cfg.max_open_sockets = 2;
    cfg.backlog_conn = 2;
    cfg.max_uri_handlers = 1;
    cfg.lru_purge_enable = true;
    cfg.send_wait_timeout = 1;
    cfg.recv_wait_timeout = 2;
    cfg.uri_match_fn = match;
    httpd_handle_t srv = NULL;
    esp_err_t err = httpd_start(&srv, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start failed (%s), the portal runs without a player", esp_err_to_name(err));
        heap_caps_free(s_buf);
        s_buf = NULL;
        return;
    }
    static const httpd_uri_t uri = { .uri = "/a", .method = HTTP_ANY, .handler = audio_handler };
    err = httpd_register_uri_handler(srv, &uri);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register failed (%s), the portal runs without a player", esp_err_to_name(err));
        return;
    }
    s_ready = true;
    ESP_LOGI(TAG, "running on port %d", AUDIO_PORT);
}
