// lang_policy - which language the device starts in. Pure logic (host test).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LANG_CODE_MAX 16    // with the terminating NUL

// Contents of the "lang" partition written by the web installer:
// "GOLANG1\n<code>\n", the rest erased. false = nothing usable there.
bool lang_parse_installer(const uint8_t *raw, size_t n, char out[LANG_CODE_MAX]);

// The code as the firmware knows it, or NULL when it does not have the language.
// Letter case does not matter, a space or '#' ends the value (device.txt).
const char *lang_known(const char *value);

// The first language the firmware has: device.txt, the choice in the portal,
// the choice in the web installer. Otherwise a device already in use stays
// Czech, as it was before languages were added, and a new one is English.
// NULL or "" = not set.
const char *lang_initial(const char *card, const char *stored, const char *installer,
                         bool used_before);
