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
    printf("http_err: all asserts passed\n");
    return 0;
}
