#include "devpass.h"

#include <string.h>

static const char ALPHABET[] = "abcdefghjkmnpqrstuvwxyz23456789";   // 31 symbolu
#define ALPHA_N      ((int)(sizeof(ALPHABET) - 1))
#define REJECT_FROM  (256 - (256 % ALPHA_N))   // 248: bajty 248-255 by zvyhodnily prvni znaky
#define MAX_ROUNDS   64                        // pojistka proti zdroji, ktery vraci jen zahazovane bajty

bool devpass_generate(devpass_rnd_t rnd, void *ctx, char *out)
{
    if (out == NULL) {
        return false;
    }
    out[0] = '\0';
    if (rnd == NULL) {
        return false;
    }
    char tmp[DEVPASS_LEN + 1];
    int have = 0;
    for (int round = 0; round < MAX_ROUNDS && have < DEVPASS_LEN; round++) {
        // jen tolik bajtu, kolik jeste chybi: zadna nahoda se nezahazuje nepouzita
        unsigned char b[DEVPASS_LEN];
        size_t need = (size_t)(DEVPASS_LEN - have);
        if (!rnd(b, need, ctx)) {
            return false;
        }
        for (size_t i = 0; i < need; i++) {
            if (b[i] < REJECT_FROM) {
                tmp[have++] = ALPHABET[b[i] % ALPHA_N];
            }
        }
    }
    if (have < DEVPASS_LEN) {
        return false;
    }
    tmp[DEVPASS_LEN] = '\0';
    memcpy(out, tmp, sizeof(tmp));
    return true;
}

bool devpass_valid(const char *s)
{
    if (s == NULL || strlen(s) != DEVPASS_LEN) {
        return false;
    }
    for (int i = 0; i < DEVPASS_LEN; i++) {
        if (strchr(ALPHABET, s[i]) == NULL) {
            return false;
        }
    }
    return true;
}
