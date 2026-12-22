#include "svc_store.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "ff.h"

#include "fs_replace.h"
#include "hal_storage.h"

static const char *TAG = "svc_store";

#define KIND_COUNT   2
#define MAX_UNKNOWN  (-2)

static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;              // .inf + cisla; vznika v svc_store_boot
static char s_inf[STORE_INF_MAX + 1];         // pod s_lock
static int  s_max[KIND_COUNT] = { MAX_UNKNOWN, MAX_UNKNOWN };   // pod s_lock
static int  s_root_files;

static bool lock(void)
{
    return s_lock != NULL && xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE;
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

// ---------------- FatFs ----------------

// "/sdcard/x" -> "0:/x"
static bool fat_path(const char *path, char *out, size_t cap)
{
    const size_t ml = strlen(HAL_STORAGE_MOUNT_POINT);
    char drv[3];
    if (strncmp(path, HAL_STORAGE_MOUNT_POINT, ml) != 0 || !hal_storage_fat_drive(drv)) {
        return false;
    }
    int n = snprintf(out, cap, "%s%s", drv, path + ml);
    return n > 0 && (size_t)n < cap;
}

// Cas zapisu; 0 kdyz soubor vznikl bez platneho casu (FAT pak ma rok 1980).
static time_t fat_time(WORD fdate, WORD ftime)
{
    struct tm tm = {
        .tm_mday = fdate & 0x1F,
        .tm_mon = ((fdate >> 5) & 0x0F) - 1,
        .tm_year = (fdate >> 9) + 80,
        .tm_sec = (ftime & 0x1F) * 2,
        .tm_min = (ftime >> 5) & 0x3F,
        .tm_hour = ftime >> 11,
        .tm_isdst = -1,
    };
    if (tm.tm_year + 1900 < 2024) {
        return 0;
    }
    time_t t = mktime(&tm);
    return (t == (time_t)-1) ? 0 : t;
}

// Projde platna jmena ve slozce (cesta VFS). false = chyba cteni.
static bool scan_dir(const char *dir, store_scan_cb cb, void *ctx)
{
    char fp[STORE_PATH_MAX];
    if (!fat_path(dir, fp, sizeof(fp))) {
        return false;
    }
    FF_DIR d;
    FRESULT r = f_opendir(&d, fp);
    if (r != FR_OK) {
        ESP_LOGW(TAG, "%s nejde otevrit (%d)", dir, (int)r);
        return false;
    }
    FILINFO fi;
    while ((r = f_readdir(&d, &fi)) == FR_OK && fi.fname[0] != '\0') {
        store_ent_t e;
        if ((fi.fattrib & AM_DIR) || strlen(fi.fname) >= sizeof(e.name) ||
            !store_name_parse(fi.fname, &e.id, &e.ext)) {
            continue;
        }
        strlcpy(e.name, fi.fname, sizeof(e.name));
        e.size = fi.fsize;
        e.mtime = fat_time(fi.fdate, fi.ftime);
        if (!cb(&e, ctx)) {
            break;
        }
    }
    f_closedir(&d);
    if (r != FR_OK) {
        ESP_LOGW(TAG, "%s nejde docist (%d)", dir, (int)r);
    }
    return r == FR_OK;
}

static void dir_path(store_ext_t ext, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", HAL_STORAGE_MOUNT_POINT, store_dir(ext));
}

typedef struct {
    store_ext_t ext;
    store_scan_cb cb;
    void *ctx;
} ext_filter_t;

static bool ext_filter_cb(const store_ent_t *e, void *ctx)
{
    const ext_filter_t *f = ctx;
    return (e->ext != f->ext) || f->cb(e, f->ctx);
}

bool svc_store_scan(store_ext_t ext, store_scan_cb cb, void *ctx)
{
    if (store_dir(ext) == NULL) {
        return false;
    }
    char dir[STORE_PATH_MAX];
    dir_path(ext, dir, sizeof(dir));
    ext_filter_t f = { ext, cb, ctx };
    return scan_dir(dir, ext_filter_cb, &f);
}

store_state_t svc_store_state(const char *path)
{
    char fp[STORE_PATH_MAX];
    if (!fat_path(path, fp, sizeof(fp))) {
        return STORE_IO_ERROR;
    }
    FRESULT r = f_stat(fp, NULL);
    if (r == FR_OK) {
        return STORE_PRESENT;
    }
    return (r == FR_NO_FILE || r == FR_NO_PATH) ? STORE_ABSENT : STORE_IO_ERROR;
}

// ---------------- Cesty ----------------

bool svc_store_file_path(const char *fname, char *out, size_t cap)
{
    store_id_t id;
    store_ext_t ext;
    return store_name_parse(fname, &id, &ext) &&
           store_path(HAL_STORAGE_MOUNT_POINT, id, ext, out, cap) > 0;
}

bool svc_store_sibling_path(const char *wav_name, store_ext_t ext, char *out, size_t cap)
{
    store_id_t id;
    store_ext_t own;
    return store_name_parse(wav_name, &id, &own) &&
           store_path(HAL_STORAGE_MOUNT_POINT, id, ext, out, cap) > 0;
}

store_state_t svc_store_sibling_state(const char *wav_name, store_ext_t ext)
{
    char p[STORE_PATH_MAX];
    return svc_store_sibling_path(wav_name, ext, p, sizeof(p)) ? svc_store_state(p)
                                                               : STORE_IO_ERROR;
}

// ---------------- Slozky a cislovani ----------------

typedef struct {
    int max[KIND_COUNT];
    int files;
} tally_t;

static bool tally_cb(const store_ent_t *e, void *ctx)
{
    tally_t *t = ctx;
    t->files++;
    if (e->id.index > t->max[e->id.kind]) {
        t->max[e->id.kind] = e->id.index;
    }
    return true;
}

static bool ensure_dir(const char *dir)
{
    char fp[STORE_PATH_MAX];
    if (!fat_path(dir, fp, sizeof(fp))) {
        return false;
    }
    FRESULT r = f_mkdir(fp);
    if (r != FR_OK && r != FR_EXIST) {
        ESP_LOGE(TAG, "slozku %s nejde zalozit (%d)", dir, (int)r);
        return false;
    }
    return true;    // kdyz je tam soubor stejneho jmena, neprojde vypis
}

// Pod s_lock. Cisla se zmeni jen kdyz se precetlo uplne vsechno.
static bool refresh(void)
{
    static const store_ext_t dirs[] = { STORE_WAV, STORE_TXT, STORE_INF };
    tally_t t = { .max = { -1, -1 }, .files = 0 };
    if (!scan_dir(HAL_STORAGE_MOUNT_POINT "/", tally_cb, &t)) {
        return false;
    }
    s_root_files = t.files;     // hlasi se, i kdyz slozky nize nepujdou zalozit
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        char dir[STORE_PATH_MAX];
        dir_path(dirs[i], dir, sizeof(dir));
        if (!ensure_dir(dir) || !scan_dir(dir, tally_cb, &t)) {
            return false;
        }
    }
    for (int k = 0; k < KIND_COUNT; k++) {
        if (t.max[k] > s_max[k]) {      // MAX_UNKNOWN je mensi nez -1
            s_max[k] = t.max[k];
        }
    }
    return true;
}

bool svc_store_boot(int *root_files)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    }
    lock();
    bool ok = refresh();
    unlock();
    if (root_files != NULL) {
        *root_files = s_root_files;
    }
    ESP_LOGI(TAG, "karta: %s, nejvyssi rec=%d task=%d, v koreni %d", ok ? "OK" : "CHYBA",
             s_max[STORE_KIND_REC], s_max[STORE_KIND_TASK], s_root_files);
    return ok;
}

int svc_store_root_files(void)
{
    return s_root_files;
}

int svc_store_max_index(store_kind_t kind)
{
    if ((unsigned)kind >= KIND_COUNT || !lock()) {
        return MAX_UNKNOWN;
    }
    if (s_max[kind] == MAX_UNKNOWN) {
        (void)refresh();    // karta pri startu nesla precist -> zkusit znovu
    }
    int m = s_max[kind];
    unlock();
    return m;
}

void svc_store_note_index(store_kind_t kind, int index)
{
    if ((unsigned)kind >= KIND_COUNT || !lock()) {
        return;
    }
    if (s_max[kind] != MAX_UNKNOWN && index > s_max[kind]) {
        s_max[kind] = index;
    }
    unlock();
}

// ---------------- .inf ----------------

// Pod s_lock: nacte .inf do s_inf a overi ho.
static store_inf_status_t inf_load(const char *path, size_t *len)
{
    *len = 0;
    // Rozdelana zmena se doresi driv, nez se obsahu uveri (mohlo by v ni byt txt=off).
    if (!fs_replace_recover(path)) {
        return STORE_INF_BAD;
    }
    int n = fs_read_all(path, s_inf, sizeof(s_inf));
    if (n == FS_READ_MISSING) {
        return STORE_INF_MISSING;
    }
    if (n < 0) {
        return STORE_INF_BAD;
    }
    *len = (size_t)n;
    return store_inf_check(s_inf, (size_t)n);
}

store_inf_status_t svc_store_inf_get(const char *wav_name, const char *key,
                                     char *out, size_t cap)
{
    if (cap > 0) {
        out[0] = '\0';
    }
    char p[STORE_PATH_MAX];
    if (!svc_store_sibling_path(wav_name, STORE_INF, p, sizeof(p)) || !lock()) {
        return STORE_INF_BAD;
    }
    size_t len;
    store_inf_status_t st = inf_load(p, &len);
    if (st == STORE_INF_OK) {
        (void)store_inf_get(s_inf, len, key, out, cap);
    }
    unlock();
    return st;
}

bool svc_store_inf_set(const char *wav_name, const char *const kv[][2], size_t n)
{
    char p[STORE_PATH_MAX];
    if (!svc_store_sibling_path(wav_name, STORE_INF, p, sizeof(p)) || !lock()) {
        return false;
    }
    size_t len;
    bool ok = inf_load(p, &len) != STORE_INF_BAD;
    for (size_t i = 0; ok && i < n; i++) {
        int r = store_inf_set(s_inf, len, sizeof(s_inf), kv[i][0], kv[i][1]);
        ok = (r >= 0);
        len = ok ? (size_t)r : len;
    }
    // PENDING = zmena je na karte potvrzena, dokonci ji pristi cteni.
    ok = ok && fs_replace_commit(p, s_inf, len) != FS_REPLACE_FAILED;
    unlock();
    if (!ok) {
        ESP_LOGW(TAG, "%s: .inf se nepodarilo zapsat", wav_name);
    }
    return ok;
}
