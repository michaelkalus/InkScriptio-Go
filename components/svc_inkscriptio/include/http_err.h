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
    SVC_ERRC_WRITE,
    SVC_ERRC_RATE_LIMITED,   // 429: docasne, pockat
    SVC_ERRC_API_DISABLED,   // 403 "api disabled": docasne, spravce vypnul API
    SVC_ERRC_DUPLICATE       // 409 "duplicate": nahravku uz ma server pod jinym klicem
} svc_err_class_t;
// 2xx->NONE, 4xx->HTTP_4XX, 5xx->HTTP_5XX, jinak (0/<100/3xx) -> TRANSPORT.
svc_err_class_t http_err_class(int http_status);
// Jemnejsi trideni podle pole "error" z tela odpovedi (NULL = neznamy).
// 429 se pozna i bez tela; ostatni 403/409 zustavaji HTTP_4XX.
svc_err_class_t http_err_class_ex(int http_status, const char *error);
#ifdef __cplusplus
}
#endif
