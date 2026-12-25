// Host test: http_range (parsing the Range request header).
#include <stdio.h>
#include "http_range.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

static bool is(const char *hdr, uint32_t size, range_res_t want, uint32_t start, uint32_t len)
{
    uint32_t s = 7777, l = 7777;
    range_res_t r = http_range_parse(hdr, size, &s, &l);
    bool ok = r == want && (want == RANGE_BAD || (s == start && l == len));
    if (!ok) {
        printf("  '%s' size %u: got %d %u+%u\n", hdr ? hdr : "NULL", (unsigned)size, r,
               (unsigned)s, (unsigned)l);
    }
    return ok;
}

int main(void)
{
    // not a usable single range: the whole file
    static const char *const all[] = {
        NULL, "", "items=0-1", "bytes=0-1,5-6", "bytes=x-1", "bytes=5-2", "bytes=-",
        "bytes", "bytes=", "bytes=5", "bytes=1-2x", "bytes=+1-2", "bytes=--5",
    };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        CHECK(is(all[i], 1000, RANGE_ALL, 0, 1000));
    }
    CHECK(is("bytes=0-1", 1000, RANGE_PART, 0, 2));
    CHECK(is("bytes=0-", 1000, RANGE_PART, 0, 1000));
    CHECK(is("bytes=999-", 1000, RANGE_PART, 999, 1));
    CHECK(is("Bytes=10-19", 1000, RANGE_PART, 10, 10));
    CHECK(is("bytes= 10-19 ", 1000, RANGE_PART, 10, 10));
    CHECK(is("bytes=990-5000", 1000, RANGE_PART, 990, 10));
    CHECK(is("bytes=-100", 1000, RANGE_PART, 900, 100));
    CHECK(is("bytes=-5000", 1000, RANGE_PART, 0, 1000));

    CHECK(is("bytes=1000-", 1000, RANGE_BAD, 0, 0));
    CHECK(is("bytes=-0", 1000, RANGE_BAD, 0, 0));

    // numbers stop at the maximum instead of wrapping around
    CHECK(is("bytes=99999999999999999999-", 1000, RANGE_BAD, 0, 0));
    CHECK(is("bytes=4294967296-", 1000, RANGE_BAD, 0, 0));
    CHECK(is("bytes=0-99999999999999999999", 1000, RANGE_PART, 0, 1000));
    CHECK(is("bytes=4294967290-", 4294967295u, RANGE_PART, 4294967290u, 5));

    CHECK(is(NULL, 0, RANGE_ALL, 0, 0));
    CHECK(is("bytes=0-", 0, RANGE_BAD, 0, 0));
    CHECK(is("bytes=-5", 0, RANGE_BAD, 0, 0));

    printf(s_fail ? "test_http_range: %d FAIL\n" : "test_http_range OK\n", s_fail);
    return s_fail != 0;
}
