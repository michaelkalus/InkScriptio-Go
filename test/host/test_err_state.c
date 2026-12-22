#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "err_state.h"

int main(void)
{
    err_class_t c; int64_t ts; bool tv; int at; uint32_t fp; bool hf;

    // class str round-trip + rozpoznani
    err_class_t o;
    assert(err_class_from_str("4xx", &o) && o == ERR_CLASS_4XX);
    assert(err_class_from_str("5xx", &o) && o == ERR_CLASS_5XX);
    assert(err_class_from_str("server", &o) && o == ERR_CLASS_SERVER);
    assert(!err_class_from_str("nesmysl", &o));   // neznama -> false

    // serialize + parse round-trip (STRUCTURED)
    char buf[160];
    assert(err_state_serialize(ERR_CLASS_5XX, 1000, true, 3, 0xDEADBEEFu, buf, sizeof(buf)) > 0);
    assert(err_state_parse(buf, &c, &ts, &tv, &at, &fp, &hf) == ERR_PARSE_STRUCTURED);
    assert(c == ERR_CLASS_5XX && ts == 1000 && tv == true && at == 3 && fp == 0xDEADBEEFu && hf == true);

    // STRUCTURED bez origin_fp (starsi strukturovany)
    assert(err_state_parse("class=4xx\nts=50\nts_valid=1\nattempts=1\n", &c,&ts,&tv,&at,&fp,&hf) == ERR_PARSE_STRUCTURED);
    assert(c == ERR_CLASS_4XX && hf == false && fp == 0 && tv == true);

    // LEGACY plain-text stary .err
    assert(err_state_parse("[upload opakovane selhal]\n", &c,&ts,&tv,&at,&fp,&hf) == ERR_PARSE_LEGACY);

    // MALFORMED: klic je, ale class nerozpoznana / ts necislo
    assert(err_state_parse("class=nesmysl\nts=100\n", &c,&ts,&tv,&at,&fp,&hf) == ERR_PARSE_MALFORMED);
    assert(err_state_parse("class=5xx\nts=abc\nattempts=1\n", &c,&ts,&tv,&at,&fp,&hf) == ERR_PARSE_MALFORMED);

    // disposition
    assert(err_disposition(ERR_CLASS_4XX,100,true,0,false,100,true,3600,0) == ERR_DISPOSITION_PARKED);
    assert(err_disposition(ERR_CLASS_5XX,100,true,0,false,200,true,3600,0) == ERR_DISPOSITION_COOLING);
    assert(err_disposition(ERR_CLASS_5XX,100,true,0,false,100+3600,true,3600,0) == ERR_DISPOSITION_RETRY);
    // config change -> RETRY i pro 4xx i v cooldownu
    assert(err_disposition(ERR_CLASS_4XX,100,true,111u,true,100,true,3600,222u) == ERR_DISPOSITION_RETRY);
    assert(err_disposition(ERR_CLASS_5XX,100,true,111u,true,150,true,3600,222u) == ERR_DISPOSITION_RETRY);
    // stejny origin -> normalni pravidla
    assert(err_disposition(ERR_CLASS_4XX,100,true,222u,true,100,true,3600,222u) == ERR_DISPOSITION_PARKED);
    // neduveryhodny cas -> RETRY (Codex B2): ts_valid=false
    assert(err_disposition(ERR_CLASS_5XX,100,false,0,false,200,true,3600,0) == ERR_DISPOSITION_RETRY);
    // now_valid=false (pred SNTP po rebootu)
    assert(err_disposition(ERR_CLASS_5XX,100,true,0,false,200,false,3600,0) == ERR_DISPOSITION_RETRY);
    // now < ts (clock sel zpet po rebootu) -> RETRY, ne COOLING navzdy
    assert(err_disposition(ERR_CLASS_5XX,100000,true,0,false,50,true,3600,0) == ERR_DISPOSITION_RETRY);

    // --- class=duplicate: trvaly stav "prepis je na webu" ---
    assert(strcmp(err_class_str(ERR_CLASS_DUPLICATE), "duplicate") == 0);
    assert(err_state_serialize(ERR_CLASS_DUPLICATE, 1000, true, 1, 7u, buf, sizeof(buf)) > 0);
    assert(strncmp(buf, "class=duplicate\n", 16) == 0);   // na tenhle zacatek spoleha portal
    assert(err_state_parse(buf, &c, &ts, &tv, &at, &fp, &hf) == ERR_PARSE_STRUCTURED);
    assert(c == ERR_CLASS_DUPLICATE && at == 1 && fp == 7u);
    // plati i po zmene server.txt (jiny otisk), po case i bez platneho casu
    assert(err_disposition(ERR_CLASS_DUPLICATE,100,true,111u,true,100,true,3600,222u) == ERR_DISPOSITION_ON_WEB);
    assert(err_disposition(ERR_CLASS_DUPLICATE,100,true,222u,true,999999,true,3600,222u) == ERR_DISPOSITION_ON_WEB);
    assert(err_disposition(ERR_CLASS_DUPLICATE,0,false,0,false,0,false,3600,222u) == ERR_DISPOSITION_ON_WEB);

    // --- .err zapsane starsim firmwarem se ctou beze zmeny ---
    static const struct { const char *txt; err_class_t cls; } OLD[] = {
        { "class=transport\nts=1791000000\nts_valid=1\nattempts=20\norigin_fp=453761427\n", ERR_CLASS_TRANSPORT },
        { "class=tls\nts=1791000000\nts_valid=1\nattempts=20\norigin_fp=453761427\n",       ERR_CLASS_TLS },
        { "class=4xx\nts=1791000000\nts_valid=1\nattempts=20\norigin_fp=453761427\n",       ERR_CLASS_4XX },
        { "class=5xx\nts=1791000000\nts_valid=1\nattempts=20\norigin_fp=453761427\n",       ERR_CLASS_5XX },
        { "class=write\nts=1791000000\nts_valid=1\nattempts=20\norigin_fp=453761427\n",     ERR_CLASS_WRITE },
        { "class=server\nts=1791000000\nts_valid=1\nattempts=0\norigin_fp=453761427\n",     ERR_CLASS_SERVER },
    };
    for (unsigned i = 0; i < sizeof(OLD) / sizeof(OLD[0]); i++) {
        assert(err_state_parse(OLD[i].txt, &c, &ts, &tv, &at, &fp, &hf) == ERR_PARSE_STRUCTURED);
        assert(c == OLD[i].cls && ts == 1791000000 && tv && hf && fp == 453761427u);
    }
    // odlozene kvuli 404 starych adres: novy otisk (v1|) -> zkusi se znovu
    assert(err_disposition(ERR_CLASS_4XX,1791000000,true,453761427u,true,1791000001,true,3600,1u) == ERR_DISPOSITION_RETRY);
    assert(err_state_parse("[upload opakovane selhal]\n", &c, &ts, &tv, &at, &fp, &hf) == ERR_PARSE_LEGACY);

    printf("err_state: all asserts passed\n");
    return 0;
}
