// http_err - ciste mapovani HTTP statusu na error-class (sec 5.1). Bez ESP.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    SVC_ERRC_NONE = 0,
    SVC_ERRC_TRANSPORT,
    SVC_ERRC_TLS,
    SVC_ERRC_HTTP_4XX,
    SVC_ERRC_HTTP_5XX,
    SVC_ERRC_WRITE
} svc_err_class_t;
// 2xx->NONE, 4xx->HTTP_4XX, 5xx->HTTP_5XX, jinak (0/<100/3xx) -> TRANSPORT.
svc_err_class_t http_err_class(int http_status);
#ifdef __cplusplus
}
#endif
