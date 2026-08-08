#include "http_err.h"
svc_err_class_t http_err_class(int http_status)
{
    if (http_status >= 200 && http_status < 300) return SVC_ERRC_NONE;
    if (http_status >= 400 && http_status < 500) return SVC_ERRC_HTTP_4XX;
    if (http_status >= 500 && http_status < 600) return SVC_ERRC_HTTP_5XX;
    return SVC_ERRC_TRANSPORT;
}
