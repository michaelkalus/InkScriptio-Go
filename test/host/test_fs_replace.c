// Host test nahrady souboru s obnovou (fs_replace) nad docasnym adresarem.
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "fs_replace.h"

static char P[64], PN[72];

static void put(const char *path, const char *s)
{
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    fputs(s, f);
    fclose(f);
}

static bool has(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static const char *get(const char *path)
{
    static char b[128];
    int n = fs_read_all(path, b, sizeof(b));
    return (n >= 0) ? b : NULL;
}

static void wipe(void)
{
    chmod(P, 0644);
    unlink(P); unlink(PN);
}

int main(void)
{
    char dir[] = "/tmp/fsreplXXXXXX";
    assert(mkdtemp(dir) != NULL);
    snprintf(P, sizeof(P), "%s/device.txt", dir);
    snprintf(PN, sizeof(PN), "%s.new", P);
    char b[8];

    // read_all: chybi / presne do bufferu / o bajt vic / adresar
    assert(fs_read_all(P, b, sizeof(b)) == FS_READ_MISSING && b[0] == '\0');
    put(P, "1234567");
    assert(fs_read_all(P, b, sizeof(b)) == 7 && strcmp(b, "1234567") == 0);
    put(P, "12345678");
    assert(fs_read_all(P, b, sizeof(b)) == FS_READ_ERROR && b[0] == '\0');
    assert(fs_read_all(dir, b, sizeof(b)) == FS_READ_ERROR);
    put(P, "");
    assert(fs_read_all(P, b, sizeof(b)) == 0);
    wipe();

    // commit: novy soubor, nahrada, zadne zbytky
    assert(fs_replace_commit(P, "a=1\n", 4) == FS_REPLACE_OK);
    assert(strcmp(get(P), "a=1\n") == 0 && !has(PN));
    assert(fs_replace_commit(P, "a=2\n", 4) == FS_REPLACE_OK);
    assert(strcmp(get(P), "a=2\n") == 0 && !has(PN));
    assert(fs_replace_commit(P, NULL, 0) == FS_REPLACE_OK && fs_read_all(P, b, sizeof(b)) == 0);
    // prilis velky obsah / neexistujici adresar -> nic
    static char big[FS_REPLACE_MAX + 1];
    memset(big, 'x', sizeof(big));
    put(P, "keep");
    assert(fs_replace_commit(P, big, sizeof(big)) == FS_REPLACE_FAILED);
    assert(strcmp(get(P), "keep") == 0 && !has(PN));
    assert(fs_replace_commit(P, big, FS_REPLACE_MAX) == FS_REPLACE_OK);
    assert(fs_replace_commit("/tmp/neexistuje-fsrepl/x.txt", "a", 1) == FS_REPLACE_FAILED);
    // soubor jen pro cteni -> odmitnuto predem, zadny viseci log
    put(P, "ro");
    chmod(P, 0444);
    if (access(P, W_OK) != 0) {   // (root by prosel)
        assert(fs_replace_commit(P, "x", 1) == FS_REPLACE_FAILED);
        assert(strcmp(get(P), "ro") == 0 && !has(PN));
    }
    wipe();

    // --- obnova ---
    // nic rozdelaneho
    assert(fs_replace_recover(P) && !has(P));
    // vypadek pri zapisu .new: neuplny log (delka nesedi) -> zmena neplati
    put(P, "old");
    put(PN, "AINOTER-CFG1 4 00000000\nne");
    assert(fs_replace_recover(P));
    assert(strcmp(get(P), "old") == 0 && !has(PN));
    // spatny soucet / spatna hlavicka / prazdny / smeti
    const char *bad[] = { "AINOTER-CFG1 3 00000000\nnew", "AINOTER-CFG2 3 0\nnew", "",
                          "garbage without newline", "AINOTER-CFG1 3 zz\nnew",
                          "AINOTER-CFG1 99999 0\nnew", "AINOTER-CFG1 3 811c9dc5 x\nnew" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        put(PN, bad[i]);
        assert(fs_replace_recover(P));
        assert(strcmp(get(P), "old") == 0 && !has(PN));
    }
    // platny log vyrobeny commitem: simulace vypadku po kroku 1 (cil stary),
    // uprostred kroku 2 (cil useknuty / prazdny / chybi) i po kroku 2
    assert(fs_replace_commit(P, "new=1\n", 6) == FS_REPLACE_OK);
    const char *valid = "AINOTER-CFG1 6 ";
    char logbuf[64];
    {
        // soucet si nechame spocitat commitem do jineho souboru a precteme log
        // pred uklidem: zopakuj zapis rucne pres znamou hodnotu FNV-1a("new=1\n")
        unsigned h = 2166136261u;
        for (const char *q = "new=1\n"; *q; q++) { h ^= (unsigned char)*q; h *= 16777619u; }
        snprintf(logbuf, sizeof(logbuf), "%s%08x\nnew=1\n", valid, h);
    }
    const char *targets[] = { "old", "ne", "", NULL, "new=1\n" };
    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        wipe();
        if (targets[i] != NULL) {
            put(P, targets[i]);
        }
        put(PN, logbuf);
        assert(fs_replace_recover(P));
        assert(strcmp(get(P), "new=1\n") == 0 && !has(PN));
        assert(fs_replace_recover(P));              // idempotentni
        assert(strcmp(get(P), "new=1\n") == 0);
    }
    // commit nejdriv doresi starou rozdelanou zmenu, pak zapise novou
    put(P, "old"); put(PN, logbuf);
    assert(fs_replace_commit(P, "z=9\n", 4) == FS_REPLACE_OK);
    assert(strcmp(get(P), "z=9\n") == 0 && !has(PN));
    // log vetsi nez jakykoli platny -> zahodi se
    {
        FILE *f = fopen(PN, "wb");
        for (int i = 0; i < 6000; i++) { fputc('x', f); }
        fclose(f);
        assert(fs_replace_recover(P));
        assert(strcmp(get(P), "z=9\n") == 0 && !has(PN));
    }
    wipe();
    rmdir(dir);
    printf("test_fs_replace OK\n");
    return 0;
}
