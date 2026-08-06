#include "job_index.h"
#include <string.h>
#include <strings.h>   // strncasecmp
#include <ctype.h>

int job_index_parse(const char *name, const char *prefix)
{
    if (name == NULL || prefix == NULL) {
        return -1;
    }
    size_t pl = strlen(prefix);
    // format: <prefix><4 cislice>.wav
    if (strlen(name) != pl + 4 + 4) {
        return -1;
    }
    if (strncasecmp(name, prefix, pl) != 0) {
        return -1;
    }
    int idx = 0;
    for (size_t i = 0; i < 4; i++) {
        char c = name[pl + i];
        if (c < '0' || c > '9') {
            return -1;
        }
        idx = idx * 10 + (c - '0');
    }
    if (strcasecmp(name + pl + 4, ".wav") != 0) {
        return -1;
    }
    return idx;
}
