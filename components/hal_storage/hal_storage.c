#include "hal_storage.h"

#include <stdlib.h>
#include "esp_vfs_fat.h"
#include "diskio_sdmmc.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "nvs_flash.h"
#include "esp_log.h"

static const char *TAG = "hal_storage";
static sdmmc_card_t *s_card = NULL;

#define BOUNCE_SECTORS 8    // 4 kB

esp_err_t hal_storage_nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS needs erase, re-initializing");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(err));
    }
    return err;
}

// Radic karty cte a zapisuje primo z bufferu volajiciho, ale ESP-IDF overuje jen
// zarovnani. Pametu RTC (malloc ji pri nedostatku jine vnitrni pameti pouzije)
// radic nevidi a na kartu by tise zapsal nuly. "false" = ovladac pouzije vlastni
// mezibuffer: pomalejsi, ale spravne.
static bool dma_buffer_ok(int slot, const void *buf, size_t size)
{
    return (esp_ptr_dma_capable(buf) || esp_ptr_external_ram(buf)) &&
           sdmmc_host_check_buffer_alignment(slot, buf, size);
}

static sdmmc_host_t host_config(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.check_buffer_alignment = dma_buffer_ok;
    return host;
}

static sdmmc_slot_config_t slot_config(void)
{
    sdmmc_slot_config_t slot = {
        .clk   = HAL_STORAGE_PIN_SD_CLK,
        .cmd   = HAL_STORAGE_PIN_SD_CMD,
        .d0    = HAL_STORAGE_PIN_SD_D0,
        .d1    = HAL_STORAGE_PIN_SD_D1,
        .d2    = HAL_STORAGE_PIN_SD_D2,
        .d3    = HAL_STORAGE_PIN_SD_D3,
        .cd    = SDMMC_SLOT_NO_CD,
        .wp    = SDMMC_SLOT_NO_WP,
        .width = 4,
        .flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP,
    };
    return slot;
}

esp_err_t hal_storage_sdcard_mount(void)
{
    if (s_card != NULL) {
        return ESP_OK;
    }
    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files              = 8,
        .allocation_unit_size   = 16 * 1024,
    };

    sdmmc_host_t host = host_config();

    sdmmc_slot_config_t slot = slot_config();

    esp_err_t err = esp_vfs_fat_sdmmc_mount(HAL_STORAGE_MOUNT_POINT, &host,
                                            &slot, &mount_cfg, &s_card);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SD mount failed: %s (karta vlozena? pull-upy?)", esp_err_to_name(err));
        s_card = NULL;
        return err;
    }
    // Mezibuffer ovladace (viz dma_buffer_ok) natrvalo: jinak si ho ovladac bere
    // z haldy pri kazdem cteni a pri nedostatku pameti cteni i zapis selze.
    // Vsechny prenosy jdou pres zamek FatFs, takze ho nikdy nepouziji dva naraz.
    void *bounce = heap_caps_malloc(BOUNCE_SECTORS * 512, MALLOC_CAP_DMA);
    if (bounce != NULL) {
        s_card->host.unaligned_multi_block_rw_max_chunk_size = BOUNCE_SECTORS;
        s_card->host.dma_aligned_buffer = bounce;
    } else {
        ESP_LOGE(TAG, "malo pameti pro mezibuffer karty");
    }
    ESP_LOGI(TAG, "SD mounted at %s", HAL_STORAGE_MOUNT_POINT);
    sdmmc_card_print_info(stdout, s_card);
    return ESP_OK;
}

bool hal_storage_sdcard_mounted(void)
{
    return s_card != NULL;
}

bool hal_storage_fat_drive(char out[3])
{
    BYTE pdrv = (s_card != NULL) ? ff_diskio_get_pdrv_card(s_card) : 0xFF;
    if (pdrv > 9) {
        return false;
    }
    out[0] = (char)('0' + pdrv);
    out[1] = ':';
    out[2] = '\0';
    return true;
}

// Chybejici karta je pri opakovanem dotazovani ocekavany stav - neplnit log.
static void driver_log_level(esp_log_level_t level)
{
    static const char *const tags[] = {
        "sdmmc_common", "sdmmc_init", "sdmmc_cmd", "sdmmc_sd", "sdmmc_io", "sdmmc_req",
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        esp_log_level_set(tags[i], level);
    }
}

// Oslovi kartu v slotu od nuly (do docasne struktury, s_card se nemeni).
static bool probe_slot(void)
{
    sdmmc_host_t host = host_config();
    // Po neuspesnem mountu je radic vypnuty, jinak ho drzi pripojena karta.
    bool own_host = (s_card == NULL);
    if (own_host) {
        if (sdmmc_host_init() != ESP_OK) {
            return false;
        }
        sdmmc_slot_config_t slot = slot_config();
        if (sdmmc_host_init_slot(host.slot, &slot) != ESP_OK) {
            sdmmc_host_deinit();
            return false;
        }
    }
    // Radic muze byt jeste v rychlem 4bitovem provozu po puvodni karte; nova
    // karta se identifikuje na 400 kHz po jednom vodici.
    sdmmc_host_set_bus_width(host.slot, 1);
    sdmmc_host_set_card_clk(host.slot, SDMMC_FREQ_PROBING);
    static sdmmc_card_t card;
    bool ok = sdmmc_card_init(&host, &card) == ESP_OK;
    free(card.host.dma_aligned_buffer);     // alokuje si ho kazdy sdmmc_card_init
    card.host.dma_aligned_buffer = NULL;
    if (own_host) {
        sdmmc_host_deinit();
    }
    return ok;
}

card_sample_t hal_storage_sdcard_sample(bool probe)
{
    card_sample_t s = CARD_SAMPLE_ABSENT;
    driver_log_level(ESP_LOG_NONE);
    if (s_card != NULL && sdmmc_get_status(s_card) == ESP_OK) {
        s = CARD_SAMPLE_ALIVE;
    } else if (probe && probe_slot()) {
        s = CARD_SAMPLE_PRESENT;
    }
    driver_log_level(CONFIG_LOG_DEFAULT_LEVEL);
    return s;
}

bool hal_storage_sdcard_alive(void)
{
    return s_card != NULL && sdmmc_get_status(s_card) == ESP_OK;
}

uint64_t hal_storage_sdcard_size(void)
{
    if (s_card == NULL) {
        return 0;
    }
    return ((uint64_t)s_card->csd.capacity) * s_card->csd.sector_size;
}
