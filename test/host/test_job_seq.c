#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "job_seq.h"

int main(void)
{
    // seq_next: monotonni, nerecykluje
    assert(seq_next(0, -1) == 1);        // prvni task, zadny soubor
    assert(seq_next(0, 0) == 1);         // task_0000 na SD
    assert(seq_next(5, 3) == 6);         // NVS vyhrava
    assert(seq_next(3, 5) == 6);         // SD vyhrava
    assert(seq_next(7, 7) == 8);
    assert(seq_next(9999, -1) == 10000); // guard >9999 resi volajici (Task 2)
    assert(seq_next(9999, 9999) == 10000);

    // install_id_format: 16 B -> 32 hex lowercase, stabilni
    uint8_t b[16] = {0x00,0x01,0x02,0x0a,0x0f,0x10,0xab,0xcd,
                     0xef,0xff,0x00,0x11,0x22,0x33,0x44,0x55};
    char out[33];
    install_id_format(b, out);
    assert(strlen(out) == 32);
    assert(strcmp(out, "0001020a0f10abcdefff001122334455") == 0);
    uint8_t z[16] = {0};
    install_id_format(z, out);
    assert(strcmp(out, "00000000000000000000000000000000") == 0);

    // rid_format: zaklad jmena + 8 znaku install_id
    const char *iid = "1a2b3c4d5e6f708192a3b4c5d6e7f809";
    char o[40];
    assert(rid_format("rec_0053", iid, o, sizeof(o)) && strcmp(o, "rec_0053-1a2b3c4d") == 0);
    assert(rid_format("rec_0053", iid, o, 18) && !rid_format("rec_0053", iid, o, 17));
    assert(!rid_format("rec_0053", "abc", o, sizeof(o)));
    assert(!rid_format("", iid, o, sizeof(o)));
    assert(!rid_format("rec_0053", iid, o, 10));
    printf("job_seq: all asserts passed\n");
    return 0;
}
