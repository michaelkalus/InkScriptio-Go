// click_filter - lowers the sound of button clicks in a recording (pure logic).
//
// A click is a burst of about 10 ms near full scale. The caller reports where in
// the recording a button was pressed or released. Near that place the loudest
// peak is found and only samples louder than their surroundings are lowered to
// the level of the surroundings. Everything else passes bit for bit.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CLICK_RATE        16                    // samples per ms
#define CLICK_HOLD        (320 * CLICK_RATE)    // samples kept back, the event comes after the sound
#define CLICK_PUSH_MAX    2048
#define CLICK_BUF         (CLICK_HOLD + CLICK_PUSH_MAX)
#define CLICK_WORK        (77 * CLICK_RATE)     // one gain per sample around a click
#define CLICK_MEM         (CLICK_BUF + CLICK_WORK)      // int16_t the caller provides
#define CLICK_EVENTS      16
#define CLICK_MIN_PEAK    3277                  // -20 dBFS, a quieter peak is not a click

typedef struct {
    int16_t *buf;                   // CLICK_BUF samples, then CLICK_WORK gains
    size_t len;
    uint32_t base;                  // position of buf[0] in the recording
    uint32_t ev[CLICK_EVENTS];
    int ev_n;
    int lowered;                    // bursts found so far
} click_filter_t;

void click_filter_init(click_filter_t *c, int16_t *mem);

// A button was pressed or released at this sample of the recording. Positions
// whose sound has already left the filter are ignored.
void click_filter_event(click_filter_t *c, uint32_t pos);

// Adds n samples (at most CLICK_PUSH_MAX). Call click_filter_pop until it
// returns 0 before the next push.
void click_filter_push(click_filter_t *c, const int16_t *pcm, size_t n);

// Takes up to max finished samples. flush = the recording ends, return all.
size_t click_filter_pop(click_filter_t *c, int16_t *out, size_t max, bool flush);
