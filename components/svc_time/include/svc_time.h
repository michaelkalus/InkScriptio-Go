// svc_time - synchronizace casu pres SNTP + formatovani ISO-8601 (UTC).
// Nastaveni systemoveho casu -> FATFS timestampuje soubory realnym casem.
#pragma once

#include <time.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Spusti SNTP klienta (neblokujici) - synchronizuje cas jakmile je sit dostupna.
// Vyzaduje uz inicializovany esp_netif (dela svc_wifi_init).
esp_err_t svc_time_init(void);

// true kdyz je systemovy cas rozumny (synchronizovany; rok >= 2024).
bool svc_time_is_valid(void);

// Naformatuje time_t jako ISO-8601 UTC "YYYY-MM-DDThh:mm:ssZ" (20 znaku + NUL).
// Vraci false kdyz t neni rozumny cas (rok < 2024 = nesynchronizovany/bogus)
// nebo je buf maly -> volajici pole vynecha.
bool svc_time_format_iso(time_t t, char *buf, size_t len);

#ifdef __cplusplus
}
#endif
