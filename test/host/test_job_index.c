#include <assert.h>
#include <stdio.h>
#include "job_index.h"

int main(void)
{
    // device list: rec_ from the highest number, then the older task_
    assert(job_slot_order(0) == 9999);
    assert(job_slot_order(9999) == 0);
    assert(job_slot_order(10000) == 19999);
    assert(job_slot_order(19999) == 10000);

    // platne
    assert(job_index_parse("rec_0007.wav", "rec_") == 7);
    assert(job_index_parse("REC_0007.WAV", "rec_") == 7);   // case-insensitive name
    assert(job_index_parse("rec_0007.wav", "REC_") == 7);   // case-insensitive prefix
    assert(job_index_parse("rEc_0007.WaV", "rec_") == 7);   // mixed-case
    assert(job_index_parse("rec_0000.wav", "rec_") == 0);
    assert(job_index_parse("rec_9999.wav", "rec_") == 9999);
    assert(job_index_parse("task_0003.wav", "task_") == 3);
    // neplatne - format
    assert(job_index_parse("rec_7.wav", "rec_") == -1);       // ne 4 cislice
    assert(job_index_parse("rec_00007.wav", "rec_") == -1);   // 5 cislic
    assert(job_index_parse("rec_0007.txt", "rec_") == -1);    // spatna pripona
    assert(job_index_parse("rec_0007.wav.part", "rec_") == -1);
    assert(job_index_parse("task_0003.wav", "rec_") == -1);   // jiny prefix
    assert(job_index_parse("rec_00a7.wav", "rec_") == -1);    // necislice
    assert(job_index_parse("xrec_0007.wav", "rec_") == -1);
    // neplatne - legacy nazvy co stary atoi scanner bral (zamerne zprisneni)
    assert(job_index_parse("rec_00012.wav", "rec_") == -1);   // 5 cislic (stare bralo 12)
    assert(job_index_parse("rec_abc.wav", "rec_") == -1);
    assert(job_index_parse("rec_0007junk.wav", "rec_") == -1);
    // NULL argumenty
    assert(job_index_parse(NULL, "rec_") == -1);
    assert(job_index_parse("rec_0007.wav", NULL) == -1);
    // Accessor basename validace (T5a): tyto MUSI byt odmitnute (< 0),
    // jinak by svc_jobs_item_state/read_txt_chunk cetly mimo job sidecary.
    assert(job_index_parse("../task_0001.wav", "task_") < 0);      // path traversal
    assert(job_index_parse("task_0001.txt", "task_") < 0);         // spatna pripona
    assert(job_index_parse("task_00007.wav", "task_") < 0);        // 5 cislic
    assert(job_index_parse("rec_0001.wav", "task_") < 0);          // cizi prefix
    assert(job_index_parse("/sdcard/task_0001.wav", "task_") < 0); // absolutni cesta
    printf("job_index: all asserts passed\n");
    return 0;
}
