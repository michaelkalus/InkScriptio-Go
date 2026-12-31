// wav_format - hlavicka WAV (PCM), sdilena zaznamem a zachranou. Bez ESP-IDF.
#pragma once

#include <stdint.h>

// ESP32 i host jsou little-endian -> primy zapis struktury.
typedef struct __attribute__((packed)) {
    char     riff[4];        // "RIFF"
    uint32_t chunk_size;     // 36 + data_size
    char     wave[4];        // "WAVE"
    char     fmt[4];         // "fmt "
    uint32_t sub1_size;      // 16
    uint16_t fmt_type;       // 1 = PCM
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t byte_rate;      // sample_rate * block_align
    uint16_t block_align;    // channels * bits/8
    uint16_t bits;
    char     data[4];        // "data"
    uint32_t data_size;      // 0 = nahravka nebyla dokoncena
} wav_header_t;

_Static_assert(sizeof(wav_header_t) == 44, "WAV header must be 44 bytes");
