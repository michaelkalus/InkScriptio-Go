// i18n - texts of the display and the portal in the selected language.
//
// Texts in the code are English. _("text") returns the translation, N_("text")
// only marks a text in static data, which goes through i18n_tr() when shown.
// tools/i18n.py collects the texts and compiles po/*.po into a table.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// The translation, or msgid itself when there is none. The result is constant
// data, it stays valid after the language changes. Safe from any task.
const char *i18n_tr(const char *msgid) __attribute__((format_arg(1)));

#define _(s)  i18n_tr(s)
#define N_(s) s

// Languages in the firmware, 0 = English. An index out of range means English.
int i18n_count(void);
const char *i18n_code(int i);       // "en", "cs", "pt_BR"
const char *i18n_name(int i);       // in the language itself, UTF-8

int i18n_current(void);
// false = the firmware does not have this language, nothing changed.
bool i18n_select(const char *code);

#ifdef __cplusplus
}
#endif
