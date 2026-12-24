// hal_storage - microSD (SDMMC 4-bit) + NVS
//
// SD piny (overeno z Waveshare BSP): CLK 16, CMD 15, D0 17, D1 18, D2 13, D3 14.
// SD slouzi pro nahravky a frontu uploadu; NVS pro konfiguraci (wifi, token).
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "card_watch.h"

#define HAL_STORAGE_MOUNT_POINT  "/sdcard"

#define HAL_STORAGE_PIN_SD_CLK   16
#define HAL_STORAGE_PIN_SD_CMD   15
#define HAL_STORAGE_PIN_SD_D0    17
#define HAL_STORAGE_PIN_SD_D1    18
#define HAL_STORAGE_PIN_SD_D2    13
#define HAL_STORAGE_PIN_SD_D3    14

#ifdef __cplusplus
extern "C" {
#endif

// Inicializace NVS (konfigurace zarizeni). Volat brzy pri bootu.
// Pri chybe (plny, novejsi nebo poskozeny oddil) NIC NEMAZE a vraci chybu:
// v NVS je WiFi, heslo zarizeni, install_id a cislovani nahravek - o jejich
// smazani rozhoduje uzivatel (cista instalace). Prazdny oddil chyba neni.
esp_err_t hal_storage_nvs_init(void);

// Namontovani SD karty na /sdcard. Vraci chybu (neabortuje) pri absenci karty.
esp_err_t hal_storage_sdcard_mount(void);

// True pokud je SD namontovana.
bool hal_storage_sdcard_mounted(void);

// Oznaceni disku karty pro prime volani FatFs ("0:"). false = nenamontovana.
bool hal_storage_fat_drive(char out[3]);

// Zepta se karty, jestli je v poradku (viz card_watch.h). S probe=true zkusi i
// znovu oslovit kartu v slotu - jen kdyz pripojena karta neodpovida a nic se
// nenahrava. Volat z jednoho tasku.
card_sample_t hal_storage_sdcard_sample(bool probe);

// Odpovida pripojena karta? Jen dotaz na stav, smi se volat z libovolneho tasku.
bool hal_storage_sdcard_alive(void);

// Kapacita SD v bajtech (0 pokud nenamontovana).
uint64_t hal_storage_sdcard_size(void);

#ifdef __cplusplus
}
#endif
