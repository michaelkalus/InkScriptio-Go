#include <assert.h>
#include <stdio.h>
#include "http_err.h"
int main(void)
{
    assert(http_err_class(200) == SVC_ERRC_NONE);
    assert(http_err_class(201) == SVC_ERRC_NONE);
    assert(http_err_class(299) == SVC_ERRC_NONE);
    assert(http_err_class(400) == SVC_ERRC_HTTP_4XX);
    assert(http_err_class(401) == SVC_ERRC_HTTP_4XX);
    assert(http_err_class(404) == SVC_ERRC_HTTP_4XX);
    assert(http_err_class(499) == SVC_ERRC_HTTP_4XX);
    assert(http_err_class(500) == SVC_ERRC_HTTP_5XX);
    assert(http_err_class(503) == SVC_ERRC_HTTP_5XX);
    assert(http_err_class(0) == SVC_ERRC_TRANSPORT);
    assert(http_err_class(-1) == SVC_ERRC_TRANSPORT);
    assert(http_err_class(99) == SVC_ERRC_TRANSPORT);
    assert(http_err_class(302) == SVC_ERRC_TRANSPORT);
    // http_err_class_ex: rozliseni docasnych chyb a duplicate podle pole "error"
    assert(http_err_class_ex(409, "duplicate") == SVC_ERRC_DUPLICATE);
    assert(http_err_class_ex(409, "not ready") == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(409, "") == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(409, NULL) == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(429, "rate limited") == SVC_ERRC_RATE_LIMITED);
    assert(http_err_class_ex(429, NULL) == SVC_ERRC_RATE_LIMITED);
    assert(http_err_class_ex(403, "api disabled") == SVC_ERRC_API_DISABLED);
    assert(http_err_class_ex(403, "insufficient scope") == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(403, NULL) == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(400, "duplicate") == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(401, "invalid api key") == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(413, "file too large") == SVC_ERRC_HTTP_4XX);
    assert(http_err_class_ex(503, "queue unavailable") == SVC_ERRC_HTTP_5XX);
    assert(http_err_class_ex(200, NULL) == SVC_ERRC_NONE);
    assert(http_err_class_ex(-1, NULL) == SVC_ERRC_TRANSPORT);
    printf("http_err: all asserts passed\n");
    return 0;
}
