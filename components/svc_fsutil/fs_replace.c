#include "fs_replace.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FS_PATH_MAX 96
#define FS_HDR_MAX  48
#define FS_MAGIC    "AINOTER-CFG1"

typedef enum { ST_ABSENT, ST_PRESENT, ST_ERROR } fstate_t;

// Rozlisuje "neexistuje" (potvrzene ENOENT) od chyby uloziste.
static fstate_t state_of(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        return ST_PRESENT;
    }
    return (errno == ENOENT) ? ST_ABSENT : ST_ERROR;
}

// Smaze soubor; true jen kdyz potvrzene neexistuje.
static bool remove_sure(const char *path)
{
    if (unlink(path) == 0) {
        return true;
    }
    return state_of(path) == ST_ABSENT;
}

static uint32_t fnv1a(const unsigned char *p, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

// Zapise cely soubor (truncate) a pocka na ulozeni.
static bool write_whole(const char *path, const void *a, size_t alen, const void *b, size_t blen)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        return false;
    }
    bool ok = (alen == 0 || fwrite(a, 1, alen, f) == alen) &&
              (blen == 0 || fwrite(b, 1, blen, f) == blen);
    ok = ok && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = (fclose(f) == 0) && ok;
    return ok;
}

int fs_read_all(const char *path, char *buf, size_t cap)
{
    if (path == NULL || buf == NULL || cap == 0) {
        return FS_READ_ERROR;
    }
    buf[0] = '\0';
    struct stat st;
    if (stat(path, &st) != 0) {
        return (errno == ENOENT) ? FS_READ_MISSING : FS_READ_ERROR;
    }
    if (!S_ISREG(st.st_mode)) {
        return FS_READ_ERROR;
    }
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return FS_READ_ERROR;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    bool bad = ferror(f) != 0;
    // presne cap-1 B: over, ze soubor uz nepokracuje
    if (!bad && n == cap - 1) {
        int c = fgetc(f);
        bad = (c != EOF) || ferror(f) != 0;
    }
    fclose(f);
    if (bad) {
        buf[0] = '\0';
        return FS_READ_ERROR;
    }
    buf[n] = '\0';
    return (int)n;
}

// Overi obsah .new v buf[0..n): hlavicka "MAGIC <len> <fnv hex>\n" + presne len
// bajtu se sedicim souctem. Vraci ukazatel na data a jejich delku, jinak NULL.
static const char *pending_payload(const char *buf, size_t n, size_t *len_out)
{
    const char *nl = memchr(buf, '\n', n < FS_HDR_MAX ? n : FS_HDR_MAX);
    if (nl == NULL) {
        return NULL;
    }
    char hdr[FS_HDR_MAX + 1];
    size_t hl = (size_t)(nl - buf);
    memcpy(hdr, buf, hl);
    hdr[hl] = '\0';
    char magic[16];
    unsigned long len = 0;
    unsigned long sum = 0;
    char tail = '\0';
    if (sscanf(hdr, "%15s %lu %8lx%c", magic, &len, &sum, &tail) != 3 ||
        strcmp(magic, FS_MAGIC) != 0 || len > FS_REPLACE_MAX) {
        return NULL;
    }
    const char *data = nl + 1;
    if (n - (hl + 1) != len ||
        fnv1a((const unsigned char *)data, len) != (uint32_t)sum) {
        return NULL;
    }
    *len_out = len;
    return data;
}

bool fs_replace_recover(const char *path)
{
    char newp[FS_PATH_MAX];
    if (path == NULL) {
        return false;
    }
    int pn = snprintf(newp, sizeof(newp), "%s.new", path);
    if (pn <= 0 || pn >= (int)sizeof(newp)) {
        return false;
    }
    fstate_t st = state_of(newp);
    if (st == ST_ABSENT) {
        return true;    // nic rozdelaneho
    }
    if (st == ST_ERROR) {
        return false;
    }
    size_t cap = FS_REPLACE_MAX + FS_HDR_MAX + 2;
    char *buf = malloc(cap);
    if (buf == NULL) {
        return false;
    }
    bool resolved;
    int n = fs_read_all(newp, buf, cap);
    size_t len = 0;
    const char *data = (n >= 0) ? pending_payload(buf, (size_t)n, &len) : NULL;
    if (n == FS_READ_ERROR && state_of(newp) != ST_PRESENT) {
        resolved = false;                 // neda se precist -> nevime
    } else if (data == NULL && n == FS_READ_ERROR) {
        // Existuje, ale je vetsi nez platny log nebo necitelny. Vetsi = neplatny
        // -> zahodit; chyba cteni se od toho neda odlisit, zkus smazat jen kdyz
        // jde bezpecne zjistit velikost.
        struct stat s2;
        resolved = (stat(newp, &s2) == 0 && (size_t)s2.st_size >= cap) && remove_sure(newp);
    } else if (data == NULL) {
        resolved = remove_sure(newp);     // neuplny / poskozeny -> zmena neplati
    } else {
        // potvrzena zmena -> dokonci (idempotentni)
        resolved = write_whole(path, data, len, NULL, 0) && remove_sure(newp);
    }
    free(buf);
    return resolved;
}

fs_replace_result_t fs_replace_commit(const char *path, const void *data, size_t len)
{
    char newp[FS_PATH_MAX];
    if (path == NULL || (data == NULL && len != 0) || len > FS_REPLACE_MAX) {
        return FS_REPLACE_FAILED;
    }
    int pn = snprintf(newp, sizeof(newp), "%s.new", path);
    if (pn <= 0 || pn >= (int)sizeof(newp)) {
        return FS_REPLACE_FAILED;
    }
    // Rozdelana zmena z drivejska se musi doresit driv, nez vznikne nova.
    if (!fs_replace_recover(path)) {
        return FS_REPLACE_FAILED;
    }
    // Cil musi jit prepsat (soubor jen pro cteni by nechal log viset navzdy).
    fstate_t st = state_of(path);
    if (st == ST_ERROR || (st == ST_PRESENT && access(path, W_OK) != 0)) {
        return FS_REPLACE_FAILED;
    }
    // 1. potvrzeni zmeny: uplny .new s hlavickou
    char hdr[FS_HDR_MAX];
    int hl = snprintf(hdr, sizeof(hdr), "%s %lu %08lx\n", FS_MAGIC, (unsigned long)len,
                      (unsigned long)fnv1a((const unsigned char *)data, len));
    if (hl <= 0 || hl >= (int)sizeof(hdr)) {
        return FS_REPLACE_FAILED;
    }
    if (!write_whole(newp, hdr, (size_t)hl, data, len)) {
        // Neuplny .new je neplatny (soucet nesedi) - kdyby nesel smazat, zahodi
        // ho pristi obnova.
        unlink(newp);
        return FS_REPLACE_FAILED;
    }
    // 2. prepis cile; 3. uklid logu
    if (!write_whole(path, data, len, NULL, 0)) {
        return FS_REPLACE_PENDING;
    }
    unlink(newp);   // kdyby zustal, obnova jen zopakuje stejny prepis
    return FS_REPLACE_OK;
}
