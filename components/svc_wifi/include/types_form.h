// types_form - changes the list of recording types from the portal form.
// Pure logic (no ESP-IDF, host test).
//
// Fields: rev (hex), and for row i = 0..TYPES_MAX-1: id<i> (0 = new type),
// name<i>, keep<i>=1, del<i>=1.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "types_cfg.h"

#define TYPES_BODY_MAX 1536

typedef enum {
    TYPES_FORM_OK = 0,
    TYPES_FORM_NO_CHANGE,   // *out is filled in too
    TYPES_FORM_BAD,
    TYPES_FORM_BAD_NAME,
    TYPES_FORM_DUP_NAME,    // letter case does not matter, the server lowercases tags
    TYPES_FORM_EMPTY,       // no type would be left
    TYPES_FORM_STALE,       // the form shows another list than cur
} types_form_res_t;

// Fingerprint of a list for the form.
uint32_t types_rev(const types_cfg_t *c);

// The list after the change goes to *out, which is valid only for OK and NO_CHANGE.
types_form_res_t types_form_apply(const types_cfg_t *cur, const char *body, size_t len,
                                  types_cfg_t *out);
