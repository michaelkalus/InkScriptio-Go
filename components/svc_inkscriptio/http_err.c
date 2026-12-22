#include "http_err.h"
#include <stddef.h>
#include <string.h>

svc_err_class_t http_err_class(int http_status)
{
    if (http_status >= 200 && http_status < 300) return SVC_ERRC_NONE;
    if (http_status >= 400 && http_status < 500) return SVC_ERRC_HTTP_4XX;
    if (http_status >= 500 && http_status < 600) return SVC_ERRC_HTTP_5XX;
    return SVC_ERRC_TRANSPORT;
}

svc_err_class_t http_err_class_ex(int http_status, const char *error)
{
    if (http_status == 429) {
        return SVC_ERRC_RATE_LIMITED;
    }
    if (error != NULL) {
        if (http_status == 403 && strcmp(error, "api disabled") == 0) {
            return SVC_ERRC_API_DISABLED;
        }
        if (http_status == 409 && strcmp(error, "duplicate") == 0) {
            return SVC_ERRC_DUPLICATE;
        }
    }
    return http_err_class(http_status);
}
