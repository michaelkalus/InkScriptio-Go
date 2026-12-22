#define _POSIX_C_SOURCE 200809L

#include "wav_rescue.h"
#include "wav_format.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#define PART_SUFFIX   ".part"
#define WAV_SUFFIX    ".wav.part"
#define RESCUE_PATH   300
#define RESCUE_BATCH  8      // prejmenovava se az po zavreni adresare
#define RESCUE_NAME   64

static bool has_suffix(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n > m && strcasecmp(s + n - m, suffix) == 0;
}

// Nacte hlavicku a overi, ze jde o nas nedokonceny zaznam.
static bool unfinished_header(FILE *f, wav_header_t *h)
{
    return fread(h, 1, sizeof(*h), f) == sizeof(*h) &&
           memcmp(h->riff, "RIFF", 4) == 0 && memcmp(h->wave, "WAVE", 4) == 0 &&
           memcmp(h->fmt, "fmt ", 4) == 0 && memcmp(h->data, "data", 4) == 0 &&
           h->fmt_type == 1 && h->block_align > 0 && h->byte_rate > 0 && h->data_size == 0;
}

bool wav_rescue_file(const char *part_path)
{
    static char wav[RESCUE_PATH];
    size_t n = strlen(part_path);
    if (!has_suffix(part_path, WAV_SUFFIX) || n >= sizeof(wav)) {
        return false;
    }
    memcpy(wav, part_path, n + 1);
    wav[n - strlen(PART_SUFFIX)] = '\0';

    struct stat st, other;
    if (stat(part_path, &st) != 0 || st.st_size <= (off_t)sizeof(wav_header_t) ||
        stat(wav, &other) == 0) {
        return false;
    }
    FILE *f = fopen(part_path, "r+b");
    if (f == NULL) {
        return false;
    }
    wav_header_t h;
    bool ok = unfinished_header(f, &h);
    if (ok) {
        uint32_t data = (uint32_t)(st.st_size - (off_t)sizeof(h));
        data -= data % h.block_align;
        ok = data >= h.byte_rate;                       // aspon 1 s
        // Konec souboru musi jit precist, jinak je poskozeny.
        ok = ok && fseek(f, (long)st.st_size - 1, SEEK_SET) == 0 && fgetc(f) != EOF;
        if (ok) {
            h.chunk_size = 36 + data;
            h.data_size = data;
            ok = fseek(f, 0, SEEK_SET) == 0 && fwrite(&h, 1, sizeof(h), f) == sizeof(h) &&
                 fflush(f) == 0 && fsync(fileno(f)) == 0;
        }
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        return false;
    }
    struct utimbuf t = { .actime = st.st_mtime, .modtime = st.st_mtime };
    (void)utime(part_path, &t);                         // cas je jen informativni
    return rename(part_path, wav) == 0;
}

int wav_rescue_dir(const char *dir)
{
    int saved = 0;
    int skip = 0;           // kandidati, kteri v adresari zustali
    while (true) {
        // static: bezi jednou pri startu v main tasku s malym stackem
        static char names[RESCUE_BATCH][RESCUE_NAME];
        int n = 0, seen = 0;
        DIR *d = opendir(dir);
        if (d == NULL) {
            return saved;
        }
        struct dirent *e;
        while (n < RESCUE_BATCH && (e = readdir(d)) != NULL) {
            if (!has_suffix(e->d_name, WAV_SUFFIX) || strlen(e->d_name) >= RESCUE_NAME) {
                continue;
            }
            if (seen++ < skip) {
                continue;
            }
            strcpy(names[n++], e->d_name);
        }
        closedir(d);
        for (int i = 0; i < n; i++) {
            static char path[RESCUE_PATH];
            int len = snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
            if (len > 0 && len < (int)sizeof(path) && wav_rescue_file(path)) {
                saved++;
            } else {
                skip++;
            }
        }
        if (n < RESCUE_BATCH) {
            return saved;
        }
    }
}
