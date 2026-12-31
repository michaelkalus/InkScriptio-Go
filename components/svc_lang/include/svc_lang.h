// svc_lang - remembers the language of the display and the portal.
//
// Order: ui_language= in device.txt, the choice in the portal (NVS), the choice
// in the web installer ("lang" partition), and then Czech for a device already
// in use and English for a new one. The caller reads and writes device.txt.
#pragma once

#include <stdbool.h>

#define SVC_LANG_KEY "ui_language"      // in device.txt; "language" in server.txt is
                                        // the language of the transcript

#ifdef __cplusplus
extern "C" {
#endif

// Recognises a new device by its empty NVS and remembers that, so that an
// interrupted first start does not make it look used. Call right after NVS is
// ready and before anything writes there (svc_wifi_device_pass_init).
void svc_lang_first_boot(void);

// Selects the language. card = value from device.txt, NULL when it is not there.
// Call before the first text is shown.
void svc_lang_boot(const char *card);

// Stores the choice in NVS; the running language does not change. false = not
// stored, or the firmware does not have the language.
bool svc_lang_store(const char *code);

#ifdef __cplusplus
}
#endif
