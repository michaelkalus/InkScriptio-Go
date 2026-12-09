#include "fs_replace.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FS_PATH_MAX 96

static bool side_path(const char *path, const char *suffix, char *out)
{
    int n = snprintf(out, FS_PATH_MAX, "%s%s", path, suffix);
    return n > 0 && n < FS_PATH_MAX;
}

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

// Smaze soubor; true i kdyz neexistoval.
static bool remove_if_any(const char *path)
{
    return unlink(path) == 0 || errno == ENOENT || !exists(path);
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

bool fs_replace_commit(const char *path, const void *data, size_t len)
{
    char newp[FS_PATH_MAX];
    char bakp[FS_PATH_MAX];
    if (path == NULL || (data == NULL && len != 0) ||
        !side_path(path, ".new", newp) || !side_path(path, ".bak", bakp)) {
        return false;
    }
    // 1. novy obsah bokem
    FILE *f = fopen(newp, "wb");
    if (f == NULL) {
        return false;
    }
    bool ok = (len == 0) || fwrite(data, 1, len, f) == len;
    ok = ok && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok) {
        unlink(newp);
        return false;
    }
    // 2. stary .bak pryc (jinak by rename v kroku 3 na FAT selhal)
    if (!remove_if_any(bakp)) {
        unlink(newp);
        return false;
    }
    // 3. odloz stary soubor
    bool had_old = exists(path);
    if (had_old && rename(path, bakp) != 0) {
        unlink(newp);
        return false;
    }
    // 4. novy na misto
    if (rename(newp, path) != 0) {
        if (had_old) {
            rename(bakp, path);   // vrat stary; kdyz selze, dokonci to recover
        }
        unlink(newp);
        return false;
    }
    // 5. stary obsah (muze obsahovat stare heslo) uz neni potreba
    unlink(bakp);
    return true;
}

void fs_replace_recover(const char *path)
{
    char newp[FS_PATH_MAX];
    char bakp[FS_PATH_MAX];
    if (path == NULL || !side_path(path, ".new", newp) || !side_path(path, ".bak", bakp)) {
        return;
    }
    if (exists(path)) {
        unlink(newp);
        unlink(bakp);
        return;
    }
    bool has_new = exists(newp);
    bool has_bak = exists(bakp);
    if (has_new && has_bak) {
        if (rename(newp, path) == 0) {
            unlink(bakp);
        } else if (rename(bakp, path) == 0) {
            unlink(newp);
        }
    } else if (has_bak) {
        rename(bakp, path);
    } else if (has_new) {
        unlink(newp);
    }
}
