#include "click_filter.h"

#include <stdlib.h>
#include <string.h>

// Where the sound can be, relative to the event. The event is late: the button
// driver waits for the contact to settle.
#define BEFORE    (100 * CLICK_RATE)
#define AFTER     (40 * CLICK_RATE)
// Extent of one click around its peak, measured on the board.
#define LEAD      (15 * CLICK_RATE)
#define TAIL      (60 * CLICK_RATE)
#define SIDE      (40 * CLICK_RATE)     // surroundings that give the target level
#define NEEDED    (AFTER + TAIL + SIDE) // sound needed after the event
#define FLOOR     100                   // -50 dBFS, the target in a quiet room
#define ENV_R     (2 * CLICK_RATE)      // peak hold on both sides of a sample
#define SMOOTH_R  CLICK_RATE            // must stay below ENV_R
#define ONE       16384
#define BLOCK     (10 * CLICK_RATE)
#define BURSTS    4                     // the contact can bounce

static int peak(const click_filter_t *c, int from, int to)
{
    int p = 0;
    from = from < 0 ? 0 : from;
    to = to > (int)c->len ? (int)c->len : to;
    for (int i = from; i < to; i++) {
        int a = abs(c->buf[i]);
        p = a > p ? a : p;
    }
    return p;
}

// Usual level of the SIDE samples from 'from': the third highest of the peaks of
// its four blocks. Another burst of the same click fills at most two of them.
static int side_level(const click_filter_t *c, int from)
{
    int top[3] = {0};
    for (int i = 0; i < SIDE / BLOCK; i++) {
        int p = peak(c, from + i * BLOCK, from + (i + 1) * BLOCK);
        for (int k = 0; k < 3; k++) {
            if (p > top[k]) {
                int t = top[k];
                top[k] = p;
                p = t;
            }
        }
    }
    return top[2];
}

// Lowers the loudest burst near the event. false = there is none.
static bool lower_burst(click_filter_t *c, uint32_t pos)
{
    int at = (int)(pos - c->base);      // negative = partly gone
    int from = at - BEFORE < 0 ? 0 : at - BEFORE;
    int to = at + AFTER > (int)c->len ? (int)c->len : at + AFTER;
    int top = -1, best = CLICK_MIN_PEAK;
    for (int i = from; i < to; i++) {
        if (abs(c->buf[i]) > best) {
            best = abs(c->buf[i]);
            top = i;
        }
    }
    if (top < 0) {
        return false;
    }
    int a = top - LEAD, b = top + TAIL;
    int before = side_level(c, a - SIDE), after = side_level(c, b);
    int target = before > after ? before : after;
    target = target < FLOOR ? FLOOR : target;
    if (best < 2 * target) {
        return false;                   // speech, not a click
    }
    a = a < 0 ? 0 : a;
    b = b > (int)c->len ? (int)c->len : b;

    // Gain = target / local peak, averaged so that it has no steps. The peak
    // hold is wider than the average, so no sample stays above the target.
    enum { W = LEAD + TAIL + 2 * SMOOTH_R };
    _Static_assert(W == CLICK_WORK, "CLICK_WORK");
    int16_t *g = c->buf + CLICK_BUF;    // 1.0 = ONE
    for (int i = 0; i < W; i++) {
        int t = top - LEAD - SMOOTH_R + i;
        int p = peak(c, t - ENV_R, t + ENV_R + 1);
        g[i] = (int16_t)(p > target ? target * ONE / p : ONE);
    }
    for (int i = a; i < b; i++) {
        int k = i - (top - LEAD - SMOOTH_R);
        int sum = 0;
        for (int j = -SMOOTH_R; j <= SMOOTH_R; j++) {
            sum += g[k + j < W ? k + j : W - 1];
        }
        int m = sum / (2 * SMOOTH_R + 1);
        if (m < ONE) {
            c->buf[i] = (int16_t)(c->buf[i] * m / ONE);
        }
    }
    c->lowered++;
    return true;
}

void click_filter_init(click_filter_t *c, int16_t *mem)
{
    memset(c, 0, sizeof(*c));
    c->buf = mem;
}

void click_filter_event(click_filter_t *c, uint32_t pos)
{
    if (c->ev_n < CLICK_EVENTS && (int32_t)(pos + AFTER - c->base) > 0) {
        c->ev[c->ev_n++] = pos;
    }
}

void click_filter_push(click_filter_t *c, const int16_t *pcm, size_t n)
{
    if (n > CLICK_BUF - c->len) {
        n = CLICK_BUF - c->len;         // only when the caller does not pop
    }
    memcpy(c->buf + c->len, pcm, n * sizeof(*pcm));
    c->len += n;
}

size_t click_filter_pop(click_filter_t *c, int16_t *out, size_t max, bool flush)
{
    int left = 0;
    for (int i = 0; i < c->ev_n; i++) {
        if (flush || (int32_t)(c->base + c->len - c->ev[i]) >= NEEDED) {
            for (int k = 0; k < BURSTS && lower_burst(c, c->ev[i]); k++) {
            }
        } else {
            c->ev[left++] = c->ev[i];
        }
    }
    c->ev_n = left;

    size_t keep = flush ? 0 : CLICK_HOLD;
    size_t n = c->len > keep ? c->len - keep : 0;
    n = n > max ? max : n;
    memcpy(out, c->buf, n * sizeof(*out));
    c->len -= n;
    c->base += n;
    memmove(c->buf, c->buf + n, c->len * sizeof(*out));
    return n;
}
