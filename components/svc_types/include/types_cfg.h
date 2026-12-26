// types_cfg - list of recording types and the format of /sdcard/types.txt.
// Pure C without ESP-IDF (host-testable).
//
//   v=1
//   next=3                    lowest id that was never assigned
//   first=75                  first rec_ number a firmware with types could create
//   type=<id>,<keep 0/1>,<name>
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TYPES_MAX      8
#define TYPE_NAME_MAX  16
#define TYPES_TXT_MAX  512
#define TYPE_ID_MAX    65000

// Ids of the default types; recordings from older firmware belong to them.
#define TYPE_ID_MEETING 1
#define TYPE_ID_TODO    2

typedef struct {
    uint16_t id;                    // permanent, never reused
    bool     keep;                  // the server keeps the audio
    char     name[TYPE_NAME_MAX + 1];
} rec_type_t;

typedef struct {
    rec_type_t t[TYPES_MAX];        // in the order the button cycles them
    int        n;
    uint16_t   next;
    uint16_t   first;
} types_cfg_t;

void types_default(types_cfg_t *c, bool meeting_keep, bool todo_keep, uint16_t first);

// 1-16 characters [A-Za-z0-9 _-], no space at either end.
bool types_name_ok(const char *name);

// false = damaged file, *out is unchanged. Empty lines, "#" comments, unknown
// keys and CRLF are fine. A `next` that is too low is corrected.
bool types_parse(const char *in, size_t len, types_cfg_t *out);

// Always LF and NUL terminated. Returns the length, -1 = does not fit.
int types_format(const types_cfg_t *c, char *out, size_t cap);

// Index in c->t, -1 = no such type.
int types_find(const types_cfg_t *c, uint16_t id);

// Id of the type after `id`, the first one after the last or for an unknown id.
uint16_t types_cycle(const types_cfg_t *c, uint16_t id);

#ifdef __cplusplus
}
#endif
