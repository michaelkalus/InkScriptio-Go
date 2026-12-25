#include "rec_ticket.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define MAC_BYTES 16

bool rec_ticket_make(const ticket_scope_t *sc, uint32_t until_s, ticket_mac_t mac,
                     char out[REC_TICKET_MAX])
{
    char msg[80];
    uint8_t m[32];
    out[0] = '\0';
    int n = snprintf(msg, sizeof(msg), "wav1|%s|%c|%08" PRIx32 "|%" PRIu32, sc->wav,
                     sc->download ? 'd' : 'p', sc->ip, until_s);
    if (n <= 0 || n >= (int)sizeof(msg) || !mac(msg, m)) {
        return false;
    }
    int l = snprintf(out, REC_TICKET_MAX, "%" PRIx32 ".", until_s);
    for (int i = 0; i < MAC_BYTES; i++) {
        l += snprintf(out + l, (size_t)(REC_TICKET_MAX - l), "%02x", m[i]);
    }
    return true;
}

bool rec_ticket_ok(const char *k, const ticket_scope_t *sc, uint32_t now_s, ticket_mac_t mac)
{
    if (k == NULL) {
        return false;
    }
    uint32_t until = 0;
    int i = 0;
    for (; i < 8 && k[i] != '.'; i++) {
        char c = k[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
        until = until * 16 + (uint32_t)(c <= '9' ? c - '0' : c - 'a' + 10);
    }
    char want[REC_TICKET_MAX];
    if (k[i] != '.' || until < now_s || !rec_ticket_make(sc, until, mac, want)) {
        return false;
    }
    // The whole text must match; the time does not depend on where it differs.
    size_t n = strlen(want);
    if (strlen(k) != n) {
        return false;
    }
    unsigned diff = 0;
    for (size_t j = 0; j < n; j++) {
        diff |= (unsigned)(k[j] ^ want[j]);
    }
    return diff == 0;
}
