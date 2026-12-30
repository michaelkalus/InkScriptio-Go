#include "i18n.h"

#include <stdatomic.h>
#include <stddef.h>
#include <string.h>

#include "i18n_table.h"

static atomic_int s_lang;

const char *i18n_tr(const char *msgid)
{
    const char *const *text = i18n_langs[atomic_load(&s_lang)].text;
    if (text == NULL || msgid == NULL) {
        return msgid;
    }
    int lo = 0, hi = i18n_ids_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = strcmp(msgid, i18n_ids[mid]);
        if (c == 0) {
            return text[mid] != NULL ? text[mid] : msgid;
        }
        if (c < 0) {
            hi = mid - 1;
        } else {
            lo = mid + 1;
        }
    }
    return msgid;
}

int i18n_count(void)
{
    return i18n_langs_n;
}

static const i18n_lang_t *lang(int i)
{
    return &i18n_langs[i >= 0 && i < i18n_langs_n ? i : 0];
}

const char *i18n_code(int i)
{
    return lang(i)->code;
}

const char *i18n_name(int i)
{
    return lang(i)->name;
}

int i18n_current(void)
{
    return atomic_load(&s_lang);
}

bool i18n_select(const char *code)
{
    for (int i = 0; code != NULL && i < i18n_langs_n; i++) {
        if (strcmp(code, i18n_langs[i].code) == 0) {
            atomic_store(&s_lang, i);
            return true;
        }
    }
    return false;
}
