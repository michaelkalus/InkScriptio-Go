#include "lang_policy.h"

#include <string.h>
#include <strings.h>

#include "i18n.h"

#define MAGIC "GOLANG1\n"

bool lang_parse_installer(const uint8_t *raw, size_t n, char out[LANG_CODE_MAX])
{
    const size_t m = sizeof(MAGIC) - 1;
    if (n <= m || memcmp(raw, MAGIC, m) != 0) {
        return false;
    }
    for (size_t i = 0; i < LANG_CODE_MAX && m + i < n; i++) {
        uint8_t c = raw[m + i];
        if (c == '\n') {
            out[i] = '\0';
            return i > 0;
        }
        if (c <= ' ' || c >= 0x7F) {
            return false;
        }
        out[i] = (char)c;
    }
    return false;
}

const char *lang_known(const char *value)
{
    size_t len = value != NULL ? strcspn(value, " \t#") : 0;
    for (int i = 0; len > 0 && i < i18n_count(); i++) {
        const char *code = i18n_code(i);
        if (strlen(code) == len && strncasecmp(code, value, len) == 0) {
            return code;
        }
    }
    return NULL;
}

const char *lang_initial(const char *card, const char *stored, const char *installer,
                         bool used_before)
{
    const char *order[] = { card, stored, installer, used_before ? "cs" : "en" };
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        const char *code = lang_known(order[i]);
        if (code != NULL) {
            return code;
        }
    }
    return "en";
}
