#include "hb_fan_rx_decode.h"

#include <string.h>

// A bit is a high pulse: long = 1, short = 0 (HB_T_SHORT_US / HB_T_LONG_US), with a low between bits.
// Pulses between PULSE_MIN and PULSE_MAX are bit halves; SPLIT_US separates short from long.
#define PULSE_MIN_US 200
#define PULSE_MAX_US 1100
#define SPLIT_US 550
// The ~9.1 ms low after a frame (HB_T_GAP_US). Anything this long or longer ends a frame.
#define GAP_MIN_US 4000

void hb_rx_decoder_reset(hb_rx_decoder_t *d)
{
    memset(d->bits, 0, sizeof(d->bits));
    d->count = 0;
    d->pending = -1;
}

static void push_bit(hb_rx_decoder_t *d, int bit)
{
    if (d->count >= HB_FRAME_BITS) {
        memmove(d->bits, d->bits + 1, HB_FRAME_BITS - 1);
        d->bits[HB_FRAME_BITS - 1] = bit ? '1' : '0';
    } else {
        d->bits[d->count] = bit ? '1' : '0';
    }
    d->count++;
}

bool hb_rx_decoder_feed(hb_rx_decoder_t *d, int level, uint32_t dur_us)
{
    if (level) {
        if (dur_us < PULSE_MIN_US || dur_us > PULSE_MAX_US) {
            hb_rx_decoder_reset(d);
            return false;
        }
        d->pending = dur_us > SPLIT_US ? 1 : 0;
        return false;
    }

    if (d->pending < 0) {
        // A low with no bit before it (start of capture, or after noise reset the decoder).
        if (dur_us >= GAP_MIN_US) {
            hb_rx_decoder_reset(d);
        }
        return false;
    }

    int bit = d->pending;
    d->pending = -1;

    if (dur_us >= GAP_MIN_US) {
        // The gap stands in for the last bit's low half.
        push_bit(d, bit);
        bool frame = d->count >= HB_FRAME_BITS;
        if (frame) {
            d->bits[HB_FRAME_BITS] = '\0';
        }
        // The next frame starts fresh. d->bits keeps this frame for the caller until the next
        // bit overwrites it.
        d->count = 0;
        return frame;
    }

    // The bit comes from the high pulse alone. The real remote's lows pair with the next bit
    // (short low before a long high), not with the previous one as our transmitter does, so the
    // low is only range-checked. Fixed bits, checksum and repeats reject noise.
    if (dur_us < PULSE_MIN_US || dur_us > PULSE_MAX_US) {
        hb_rx_decoder_reset(d);
        return false;
    }
    push_bit(d, bit);
    return false;
}
