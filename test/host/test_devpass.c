// Host test generatoru hesla zarizeni (devpass).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "devpass.h"

typedef struct { unsigned v; int mode; int calls; } src_t;

// mode 0: citac 0,1,2,... (vsechny bajty stejne casto), 1: same 255 (vse se
// zahodi), 2: selhani, 3: same 0, 4: selhani az pri druhem volani + same 250
static bool src(void *buf, size_t n, void *ctx)
{
    src_t *s = ctx;
    s->calls++;
    if (s->mode == 2 || (s->mode == 4 && s->calls > 1)) {
        return false;
    }
    unsigned char *b = buf;
    for (size_t i = 0; i < n; i++) {
        b[i] = (s->mode == 1) ? 255 : (s->mode == 3) ? 0 : (s->mode == 4) ? 250
                                                                         : (unsigned char)(s->v++);
    }
    return true;
}

int main(void)
{
    char pw[DEVPASS_LEN + 1];
    src_t s = { 0, 0, 0 };
    assert(devpass_generate(src, &s, pw));
    assert(strlen(pw) == DEVPASS_LEN && devpass_valid(pw));
    assert(strcmp(pw, "abcdefgh") == 0);            // bajty 0..7 -> prvnich 8 symbolu

    // rovnomernost: pres cely cyklus bajtu 0..255 je kazdy symbol stejne casto
    int hist[128] = { 0 };
    int total = 0;
    s = (src_t){ 0, 0, 0 };
    for (int i = 0; i < 31 * 8; i++) {              // 31*8 hesel * 8 znaku
        assert(devpass_generate(src, &s, pw));
        for (int k = 0; k < DEVPASS_LEN; k++) {
            hist[(unsigned char)pw[k]]++;
            total++;
        }
    }
    int minc = total, maxc = 0, kinds = 0;
    for (int c = 0; c < 128; c++) {
        if (hist[c] > 0) {
            kinds++;
            if (hist[c] < minc) { minc = hist[c]; }
            if (hist[c] > maxc) { maxc = hist[c]; }
        }
    }
    assert(kinds == 31);
    assert(minc == 64 && maxc == 64);               // 8 celych cyklu bajtu 0..255, presne rovnomerne
    assert(hist['i'] == 0 && hist['l'] == 0 && hist['o'] == 0 && hist['0'] == 0 && hist['1'] == 0);

    // zdroj, ktery dava jen zahazovane bajty: skonci (zadna nekonecna smycka), bez hesla
    s = (src_t){ 0, 1, 0 };
    strcpy(pw, "xxxxxxxx");
    assert(!devpass_generate(src, &s, pw) && pw[0] == '\0' && s.calls == 64);
    // selhani zdroje hned / v prubehu
    s = (src_t){ 0, 2, 0 };
    assert(!devpass_generate(src, &s, pw) && pw[0] == '\0');
    s = (src_t){ 0, 4, 0 };
    assert(!devpass_generate(src, &s, pw) && pw[0] == '\0');
    // same nuly jsou platny vystup zdroje (kvalitu nahody modul neposuzuje)
    s = (src_t){ 0, 3, 0 };
    assert(devpass_generate(src, &s, pw) && strcmp(pw, "aaaaaaaa") == 0);
    assert(!devpass_generate(NULL, NULL, pw) && !devpass_generate(src, &s, NULL));

    assert(devpass_valid("abcdefgh") && devpass_valid("23456789"));
    assert(!devpass_valid("abcdefg") && !devpass_valid("abcdefghj") && !devpass_valid(""));
    assert(!devpass_valid("abcdefgi") && !devpass_valid("abcdefg0") && !devpass_valid("ABCDEFGH"));
    assert(!devpass_valid("abcd efg") && !devpass_valid(NULL));
    printf("test_devpass OK\n");
    return 0;
}
