// Tests of components/i18n with a small table instead of the generated one.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "i18n.h"
#include "i18n_table.h"

static const char *const ids[] = { "A", "Back", "Card %d", "Not translated", "a", 0 };
static const char *const cs[] = { "Aa", "Zpet", "Karta %d", 0, "aa", 0 };
const i18n_lang_t i18n_langs[] = { { "en", "English", 0 }, { "cs", "Cestina", cs } };
const int i18n_langs_n = 2;
const char *const *const i18n_ids = ids;
const int i18n_ids_n = 5;

static const char *const STATIC_TEXT = N_("Back");

int main(void)
{
    assert(i18n_count() == 2 && i18n_current() == 0);
    assert(strcmp(_("Back"), "Back") == 0);

    assert(i18n_select("cs") && i18n_current() == 1);
    assert(strcmp(_("A"), "Aa") == 0);                  // first, last and between
    assert(strcmp(_("a"), "aa") == 0);
    assert(strcmp(i18n_tr(STATIC_TEXT), "Zpet") == 0);
    char b[16];
    snprintf(b, sizeof(b), _("Card %d"), 7);
    assert(strcmp(b, "Karta 7") == 0);
    assert(strcmp(_("Not translated"), "Not translated") == 0);
    assert(strcmp(_("Unknown"), "Unknown") == 0);
    assert(strcmp(_(""), "") == 0);

    assert(!i18n_select("xx") && !i18n_select("") && !i18n_select(NULL));
    assert(i18n_current() == 1);                        // unchanged
    assert(strcmp(i18n_code(1), "cs") == 0 && strcmp(i18n_name(1), "Cestina") == 0);
    assert(strcmp(i18n_code(-1), "en") == 0 && strcmp(i18n_name(2), "English") == 0);
    assert(i18n_select("en") && strcmp(_("Back"), "Back") == 0);
    puts("test_i18n OK");
    return 0;
}
