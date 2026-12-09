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

static char P[64], PN[72], PB[72];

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
    static char b[64];
    int n = fs_read_all(path, b, sizeof(b));
    return (n >= 0) ? b : NULL;
}

static void wipe(void)
{
    unlink(P); unlink(PN); unlink(PB);
}

int main(void)
{
    char dir[] = "/tmp/fsreplXXXXXX";
    assert(mkdtemp(dir) != NULL);
    snprintf(P, sizeof(P), "%s/device.txt", dir);
    snprintf(PN, sizeof(PN), "%s.new", P);
    snprintf(PB, sizeof(PB), "%s.bak", P);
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
    assert(fs_replace_commit(P, "a=1\n", 4));
    assert(strcmp(get(P), "a=1\n") == 0 && !has(PN) && !has(PB));
    assert(fs_replace_commit(P, "a=2\n", 4));
    assert(strcmp(get(P), "a=2\n") == 0 && !has(PN) && !has(PB));
    // stary zapomenuty .bak / .new commit nerozbije
    put(PB, "stale"); put(PN, "stale");
    assert(fs_replace_commit(P, "a=3\n", 4));
    assert(strcmp(get(P), "a=3\n") == 0 && !has(PN) && !has(PB));
    // prazdny obsah
    assert(fs_replace_commit(P, NULL, 0) && fs_read_all(P, b, sizeof(b)) == 0);
    // commit do neexistujiciho adresare selze a nic nevytvori
    assert(!fs_replace_commit("/tmp/neexistuje-fsrepl/x.txt", "a", 1));
    wipe();

    // recover: vypadek pri zapisu .new (stary soubor na miste) -> stary zustane
    put(P, "old"); put(PN, "par");
    fs_replace_recover(P);
    assert(strcmp(get(P), "old") == 0 && !has(PN) && !has(PB));
    wipe();
    // vypadek po kroku 2 pred krokem 3 je totez; po kroku 3 (path chybi, .new + .bak)
    put(PN, "new"); put(PB, "old");
    fs_replace_recover(P);
    assert(strcmp(get(P), "new") == 0 && !has(PN) && !has(PB));
    wipe();
    // vypadek po kroku 4 pred krokem 5 (path novy + .bak) -> novy zustane
    put(P, "new"); put(PB, "old");
    fs_replace_recover(P);
    assert(strcmp(get(P), "new") == 0 && !has(PB));
    wipe();
    // jen .bak (napr. selhany navrat v kroku 4) -> vrati stary
    put(PB, "old");
    fs_replace_recover(P);
    assert(strcmp(get(P), "old") == 0 && !has(PB));
    wipe();
    // jen .new bez puvodniho souboru -> nedokonceny prvni zapis se zahodi
    put(PN, "par");
    fs_replace_recover(P);
    assert(!has(P) && !has(PN));
    // nic -> nic
    fs_replace_recover(P);
    assert(!has(P));
    // obnova je idempotentni
    put(PN, "new"); put(PB, "old");
    fs_replace_recover(P);
    fs_replace_recover(P);
    assert(strcmp(get(P), "new") == 0);
    wipe();
    rmdir(dir);
    printf("test_fs_replace OK\n");
    return 0;
}
