#include "store_name.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>   // strcasecmp, strncasecmp

static const char *const KIND_PREFIX[] = { "rec_", "task_" };
#define KIND_COUNT (sizeof(KIND_PREFIX) / sizeof(KIND_PREFIX[0]))

// Poradi = store_ext_t.
static const struct {
    const char *ext;
    const char *dir;
} EXT[STORE_EXT_COUNT] = {
    [STORE_WAV]  = { ".wav",      "recordings" },
    [STORE_PART] = { ".wav.part", "recordings" },
    [STORE_TXT]  = { ".txt",      "transcripts" },
    [STORE_INF]  = { ".inf",      "system" },
    [STORE_JOB]  = { ".job",      "system" },
    [STORE_ERR]  = { ".err",      "system" },
};

static bool ext_ok(store_ext_t ext)
{
    return (unsigned)ext < STORE_EXT_COUNT;
}

bool store_name_parse(const char *fname, store_id_t *id, store_ext_t *ext)
{
    if (fname == NULL) {
        return false;
    }
    for (size_t k = 0; k < KIND_COUNT; k++) {
        size_t pl = strlen(KIND_PREFIX[k]);
        if (strncasecmp(fname, KIND_PREFIX[k], pl) != 0) {
            continue;
        }
        int index = 0;
        for (size_t i = pl; i < pl + 4; i++) {
            if (fname[i] < '0' || fname[i] > '9') {   // zachyti i konec retezce
                return false;
            }
            index = index * 10 + (fname[i] - '0');
        }
        for (int e = 0; e < STORE_EXT_COUNT; e++) {
            if (strcasecmp(fname + pl + 4, EXT[e].ext) == 0) {
                id->kind = (store_kind_t)k;
                id->index = index;
                *ext = (store_ext_t)e;
                return true;
            }
        }
        return false;
    }
    return false;
}

const char *store_dir(store_ext_t ext)
{
    return ext_ok(ext) ? EXT[ext].dir : NULL;
}

int store_path(const char *root, store_id_t id, store_ext_t ext, char *out, size_t cap)
{
    if (root == NULL || out == NULL || !ext_ok(ext) || (unsigned)id.kind >= KIND_COUNT ||
        id.index < 0 || id.index > 9999) {
        return -1;
    }
    int n = snprintf(out, cap, "%s/%s/%s%04d%s", root, EXT[ext].dir, KIND_PREFIX[id.kind],
                     id.index, EXT[ext].ext);
    return (n > 0 && (size_t)n < cap) ? n : -1;
}
