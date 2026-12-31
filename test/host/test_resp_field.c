// Host test cteni top-level stringu z (i useknute) JSON odpovedi.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "resp_field.h"

int main(void)
{
    char o[64];
    assert(resp_top_string("{\"job_id\": \"abc-1\", \"status\": \"queued\"}", "job_id", o, sizeof(o)));
    assert(strcmp(o, "abc-1") == 0);
    assert(resp_top_string("{\"job_id\": \"abc-1\", \"status\": \"queued\"}", "status", o, sizeof(o)));
    assert(strcmp(o, "queued") == 0);

    // opakovane nahrani hotove nahravky: odpoved useknuta uprostred transcriptu
    char big[2048] = "{\"job_id\": \"0b6f\", \"status\": \"done\", \"transcript\": \"";
    size_t n = strlen(big);
    memset(big + n, 'a', 1000);
    char cut[512] = {0};
    memcpy(cut, big, sizeof(cut) - 1);
    assert(resp_top_string(cut, "job_id", o, sizeof(o)) && strcmp(o, "0b6f") == 0);
    assert(!resp_top_string(cut, "transcript", o, sizeof(o)));   // hodnota neni cela
    assert(o[0] == '\0');
    assert(!resp_top_string(cut, "error", o, sizeof(o)));

    // chybove odpovedi serveru
    assert(resp_top_string("{\"error\": \"duplicate\", \"job_id\": \"x\"}", "error", o, sizeof(o)));
    assert(strcmp(o, "duplicate") == 0);
    assert(resp_top_string("{\"error\": \"api disabled\"}", "error", o, sizeof(o)));
    assert(strcmp(o, "api disabled") == 0);

    // klic az za vnorenou hodnotou; vnoreny stejnojmenny klic a text se ignoruji
    const char *nest = " { \"a\":{\"error\":\"ne\",\"z\":[1,\"}]\\\"\"]}, \"n\":-1.5, \"t\":true,"
                       " \"s\":\"x\\\"error\\\":\\\"ne\", \"error\" : \"ano\" }";
    assert(resp_top_string(nest, "error", o, sizeof(o)) && strcmp(o, "ano") == 0);
    assert(!resp_top_string("{\"a\":{\"error\":\"ne\"}}", "error", o, sizeof(o)));

    // ne-string, escape v hodnote, preteceni, prazdna hodnota
    assert(!resp_top_string("{\"job_id\": 12}", "job_id", o, sizeof(o)));
    assert(!resp_top_string("{\"job_id\": null}", "job_id", o, sizeof(o)));
    assert(!resp_top_string("{\"job_id\": \"a\\nb\"}", "job_id", o, sizeof(o)));
    assert(!resp_top_string("{\"job_id\": \"a\nb\"}", "job_id", o, sizeof(o)));   // syrovy ridici znak
    char s4[4];
    assert(!resp_top_string("{\"job_id\": \"abcd\"}", "job_id", s4, sizeof(s4)) && s4[0] == '\0');
    assert(resp_top_string("{\"job_id\": \"abc\"}", "job_id", s4, sizeof(s4)));
    assert(resp_top_string("{\"job_id\": \"\"}", "job_id", o, sizeof(o)) && o[0] == '\0');

    // nesmysly a kazde mozne useknuti: nesmi cist za konec
    assert(!resp_top_string("", "a", o, sizeof(o)));
    assert(!resp_top_string(NULL, "a", o, sizeof(o)));
    assert(!resp_top_string("<html>403</html>", "error", o, sizeof(o)));
    assert(!resp_top_string("[\"error\"]", "error", o, sizeof(o)));
    for (size_t i = 0; i < strlen(nest); i++) {
        char part[256] = {0};
        memcpy(part, nest, i);
        bool r = resp_top_string(part, "error", o, sizeof(o));
        assert(!r || strcmp(o, "ano") == 0);
    }
    printf("resp_field: all asserts passed\n");
    return 0;
}
