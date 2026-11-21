// Turns received pulse durations (from CC1101 GDO2 in async receive mode) into 22-bit frames.
// Pure C, no ESP-IDF dependencies; host-tested against the Flipper captures (test/test_rx_decode.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "hb_fan_frame.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char bits[HB_FRAME_BITS + 1];  // last 22 bits seen since the last gap, oldest first
    int count;                     // bits seen since the last gap (may exceed 22 if noise came first)
    int pending;                   // bit decided by the last high pulse, waiting for its low; -1 if none
} hb_rx_decoder_t;

void hb_rx_decoder_reset(hb_rx_decoder_t *d);

// Feeds one pulse: level 1 = carrier on, 0 = off; duration in microseconds. Consecutive pulses
// must alternate levels (merge same-level runs before feeding). Returns true when a frame gap
// ends a run of at least 22 bits; the last 22 bits are then in d->bits (not yet validated, use
// hb_frame_parse()).
bool hb_rx_decoder_feed(hb_rx_decoder_t *d, int level, uint32_t dur_us);

#ifdef __cplusplus
}
#endif
