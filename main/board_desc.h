// board_desc - oznaceni desky na pevnem miste obrazu aplikace (offset 288,
// hned za esp_app_desc_t). Cte ho webovy instalator a tools/check-image.py.
// Po prvnim verejnem vydani se rozvrzeni NESMI menit; nova podoba = novy layout.
#pragma once

#include <stdint.h>

#define GO_BOARD_MAGIC   0x4F474B49u   // bajty "IKGO"
#define GO_BOARD_LAYOUT  1u
#define GO_BOARD_ID      "waveshare-esp32-s3-lcd-1.54"

typedef struct {
    uint32_t magic;
    uint32_t layout;
    char     board[32];     // ukoncene NUL, zbytek nuly
    uint32_t reserved[6];   // nuly
} go_board_desc_t;

_Static_assert(sizeof(go_board_desc_t) == 64, "go_board_desc_t: pevne rozvrzeni");
_Static_assert(sizeof(GO_BOARD_ID) <= 32, "GO_BOARD_ID: nejvys 31 znaku");

extern const go_board_desc_t go_board_desc;
