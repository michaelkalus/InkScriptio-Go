// rec_ticket - signature in audio URLs (plain C, host test). The audio server
// runs on its own port, where the browser does not send the portal password.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define REC_TICKET_MAX 48

typedef bool (*ticket_mac_t)(const char *msg, uint8_t out[32]);   // full HMAC-SHA256; false = failed

typedef struct {
    const char *wav;     // canonical name, rec_0052.wav
    uint32_t ip;         // IPv4 address of the client the page was sent to
    bool download;       // purpose: download or playback
} ticket_scope_t;

// Signs exactly "wav1|<wav>|<p or d>|<ip as 8 hex>|<until_s>". The text is
// "<until hex>.<32 hex>" (first 16 bytes of the MAC). false = out is empty.
bool rec_ticket_make(const ticket_scope_t *sc, uint32_t until_s, ticket_mac_t mac,
                     char out[REC_TICKET_MAX]);
bool rec_ticket_ok(const char *k, const ticket_scope_t *sc, uint32_t now_s, ticket_mac_t mac);
