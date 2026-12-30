// Host test: rec_ticket (signed audio URLs).
#include <stdio.h>
#include <string.h>
#include "rec_ticket.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

static char s_msg[96];

// Every input byte changes every output byte.
static bool mac(const char *msg, uint8_t out[32])
{
    snprintf(s_msg, sizeof(s_msg), "%s", msg);
    uint32_t h = 2166136261u;
    for (const char *p = msg; *p != '\0'; p++) {
        h = (h ^ (uint8_t)*p) * 16777619u;
    }
    for (int i = 0; i < 32; i++) {
        h = (h ^ (uint32_t)i) * 16777619u;
        out[i] = (uint8_t)(h >> 13);
    }
    return true;
}

// Leaves a result behind, as a half-finished computation could.
static bool mac_fails(const char *msg, uint8_t out[32])
{
    mac(msg, out);
    return false;
}

int main(void)
{
    const ticket_scope_t sc = { .wav = "rec_0052.wav", .ip = 0xC0A80117u, .download = false };
    char k[REC_TICKET_MAX], x[REC_TICKET_MAX + 8];

    CHECK(rec_ticket_make(&sc, 21600, mac, k));
    CHECK(strcmp(s_msg, "wav1|rec_0052.wav|p|c0a80117|21600") == 0);
    CHECK(strncmp(k, "5460.", 5) == 0 && strlen(k) == 5 + 32);
    CHECK(rec_ticket_ok(k, &sc, 0, mac));
    CHECK(rec_ticket_ok(k, &sc, 21600, mac));
    CHECK(!rec_ticket_ok(k, &sc, 21601, mac));

    // valid only for the same recording, client and purpose
    ticket_scope_t other = sc;
    other.wav = "rec_0053.wav";
    CHECK(!rec_ticket_ok(k, &other, 0, mac));
    other = sc;
    other.ip++;
    CHECK(!rec_ticket_ok(k, &other, 0, mac));
    other = sc;
    other.download = true;
    CHECK(!rec_ticket_ok(k, &other, 0, mac));
    CHECK(rec_ticket_make(&other, 3600, mac, x));
    CHECK(strcmp(s_msg, "wav1|rec_0052.wav|d|c0a80117|3600") == 0);
    CHECK(rec_ticket_ok(x, &other, 0, mac) && !rec_ticket_ok(x, &sc, 0, mac));

    // later expiry with the original MAC
    snprintf(x, sizeof(x), "5461%s", strchr(k, '.'));
    CHECK(!rec_ticket_ok(x, &sc, 0, mac));

    // each changed MAC character
    for (size_t i = 5; i < strlen(k); i++) {
        strcpy(x, k);
        x[i] = (x[i] == '0') ? '1' : '0';
        CHECK(!rec_ticket_ok(x, &sc, 0, mac));
    }

    // text that is not exactly what make() writes
    snprintf(x, sizeof(x), "%.*s", (int)strlen(k) - 1, k);
    CHECK(!rec_ticket_ok(x, &sc, 0, mac));
    snprintf(x, sizeof(x), "%s0", k);
    CHECK(!rec_ticket_ok(x, &sc, 0, mac));
    snprintf(x, sizeof(x), "0%s", k);
    CHECK(!rec_ticket_ok(x, &sc, 0, mac));
    snprintf(x, sizeof(x), "100005460%s", strchr(k, '.'));
    CHECK(!rec_ticket_ok(x, &sc, 0, mac));
    bool upper = false;
    strcpy(x, k);
    for (char *p = x; *p != '\0'; p++) {
        if (*p >= 'a' && *p <= 'f') {
            *p = (char)(*p - 'a' + 'A');
            upper = true;
        }
    }
    CHECK(upper && !rec_ticket_ok(x, &sc, 0, mac));
    CHECK(!rec_ticket_ok("", &sc, 0, mac));
    CHECK(!rec_ticket_ok(NULL, &sc, 0, mac));
    CHECK(!rec_ticket_ok(".", &sc, 0, mac));

    // a failed MAC neither issues nor accepts anything
    CHECK(!rec_ticket_ok(k, &sc, 0, mac_fails));
    strcpy(x, "old");
    CHECK(!rec_ticket_make(&sc, 21600, mac_fails, x) && x[0] == '\0');

    // the longest expiry still fits
    CHECK(rec_ticket_make(&sc, 0xFFFFFFFFu, mac, k) && rec_ticket_ok(k, &sc, 0xFFFFFFFFu, mac));

    printf(s_fail ? "test_rec_ticket: %d FAIL\n" : "test_rec_ticket OK\n", s_fail);
    return s_fail != 0;
}
