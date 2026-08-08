// fnv1a - ciste FNV-1a 32-bit nad C-stringem (sdilene pro config fingerprinty).
// Vlastni header (bez esp_err.h), aby slo host-testovat.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t fsutil_fnv1a_str(const char *s);
#ifdef __cplusplus
}
#endif
