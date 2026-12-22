// batlog_core - cista logika zaznamu baterie (bez ESP-IDF): kdy psat a jak.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BATLOG_PERIOD_US  (60 * 1000000LL)
#define BATLOG_LINE_MAX   128
#define BATLOG_HEADER     "time,file,event,rec_s,mv,charging,screen_on\n"

typedef struct {
    bool active;
    bool started;       // radek "start" uz padl
    int64_t start_us;
    int64_t next_us;    // kdy ma byt dalsi radek "run"
    char name[40];      // jmeno WAV bez cesty
} batlog_t;

void batlog_begin(batlog_t *b, const char *path, int64_t now_us);

// "start" / "run", kdyz je cas na radek; jinak NULL. Posune plan.
const char *batlog_due(batlog_t *b, int64_t now_us);

// Radek CSV vcetne \n. time = ISO nebo "" (cas neni znamy). false = nevejde se.
bool batlog_format(const batlog_t *b, char *out, size_t len, const char *time,
                   const char *event, int64_t now_us, int mv, bool charging, bool screen_off);
