// http_range - the Range request header (plain C, host test).
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum { RANGE_ALL, RANGE_PART, RANGE_BAD } range_res_t;   // 200 / 206 / 416

// NULL header, another unit, several ranges or a syntax error = ALL (the whole
// file). PART always lies inside the file. start and len are not set for BAD.
range_res_t http_range_parse(const char *hdr, uint32_t size, uint32_t *start, uint32_t *len);
