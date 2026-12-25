// audio_srv - sends recordings to the browser from its own small HTTP server
// (port 8080), so that a long transfer never blocks the portal. One transfer at
// a time. URLs carry a signature, see rec_ticket.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_http_server.h"

// Once, after the portal runs in STA mode. When it fails, there is no player.
void audio_srv_start(void);

// Signed URL for the client that sent this page request. false = no player.
#define AUDIO_URL_MAX 128
bool audio_srv_url(httpd_req_t *req, const char *wav, bool download, char *out, size_t cap);

// Running transfer of a whole file (not playback in parts), for the page.
// false = none. Stop works only for the id that the page has shown.
bool audio_srv_download(char wav[16], int *pct, uint32_t *id);
void audio_srv_stop_download(uint32_t id);
