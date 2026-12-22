#include "board_desc.h"

const __attribute__((section(".rodata_custom_desc"))) go_board_desc_t go_board_desc = {
    .magic  = GO_BOARD_MAGIC,
    .layout = GO_BOARD_LAYOUT,
    .board  = GO_BOARD_ID,
};
