// Tests of components/svc_lang/lang_policy.c with a small table of languages.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "i18n_table.h"
#include "lang_policy.h"

static const char *const none[] = { 0 };
const i18n_lang_t i18n_langs[] = { { "en", "English", 0 }, { "cs", "Cestina", none }, { "pt_BR", "Portugues", none } };
const int i18n_langs_n = 3;
const char *const *const i18n_ids = none;
const int i18n_ids_n = 0;

static bool starts(const char *card, const char *nvs, const char *inst, bool used, const char *want)
{
    return strcmp(lang_initial(card, nvs, inst, used), want) == 0;
}

static bool parse(const char *text, size_t n, char out[LANG_CODE_MAX])
{
    uint8_t raw[64];
    memset(raw, 0xFF, sizeof(raw));
    memcpy(raw, text, strlen(text));
    return lang_parse_installer(raw, n, out);
}

int main(void)
{
    assert(starts("en", "cs", NULL, true, "en"));
    assert(starts("xx", "cs", NULL, false, "cs"));      // unknown = next in the order
    assert(starts(NULL, "cs", "en", false, "cs"));
    assert(starts(NULL, "xx", "cs", false, "cs"));
    assert(starts(NULL, NULL, "cs", false, "cs"));
    assert(starts(NULL, NULL, "en", true, "en"));
    assert(starts(NULL, NULL, NULL, true, "cs"));       // update of a device in use
    assert(starts(NULL, NULL, NULL, false, "en"));
    assert(starts("", "", "", true, "cs"));

    assert(strcmp(lang_known("CS"), "cs") == 0);
    assert(strcmp(lang_known("pt_br  # note"), "pt_BR") == 0);
    assert(strcmp(lang_known("cs#note"), "cs") == 0);
    assert(lang_known("c") == NULL && lang_known("csx") == NULL && lang_known(" cs") == NULL);
    assert(lang_known("") == NULL && lang_known(NULL) == NULL && lang_known("#cs") == NULL);

    char c[LANG_CODE_MAX];
    assert(parse("GOLANG1\ncs\n", 64, c) && strcmp(c, "cs") == 0);
    assert(parse("GOLANG1\npt_BR\n", 64, c) && strcmp(c, "pt_BR") == 0);
    assert(parse("GOLANG1\n123456789012345\n", 64, c) && strlen(c) == LANG_CODE_MAX - 1);
    assert(!parse("GOLANG1\n1234567890123456\n", 64, c));
    assert(!parse("", 64, c));                          // erased
    assert(!parse("GOLANG1\ncs", 64, c));               // no end
    assert(!parse("GOLANG1\ncs\n", 10, c));             // end past the data
    assert(!parse("GOLANG1\n\n", 64, c));
    assert(!parse("GOLANG2\ncs\n", 64, c));
    assert(!parse("GOLANG1\nc\x01\n", 64, c));
    assert(!parse("GOLANG1\ncs\n", 3, c));
    puts("test_lang_policy OK");
    return 0;
}
