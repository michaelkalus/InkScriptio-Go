#include "job_seq.h"

uint32_t seq_next(uint32_t stored, int sd_max)
{
    uint32_t sd = (sd_max < 0) ? 0u : (uint32_t)sd_max;
    uint32_t base = (stored > sd) ? stored : sd;
    return base + 1u;
}

void install_id_format(const uint8_t bytes[16], char out[33])
{
    static const char hexd[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        out[i * 2]     = hexd[(bytes[i] >> 4) & 0xF];
        out[i * 2 + 1] = hexd[bytes[i] & 0xF];
    }
    out[32] = '\0';
}
