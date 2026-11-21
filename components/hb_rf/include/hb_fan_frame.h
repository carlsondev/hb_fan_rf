// Harbor Breeze / Rhine 7098T fan remote frame format (pure C, no ESP-IDF deps).
//
// Decoded from Flipper captures of the Living Room (DIP 0001) and Bedroom (DIP 1100) remotes.
// 22 bits, sent MSB first. '1' = long high + short low, '0' = short high + long low.
//
//   bit:  0  1-3  4-7   8-13    14     15-16  17  18-21
//         0  111  ADDR  111111  LIGHT  SPEED  1   CHECKSUM
//
// LIGHT (bit 14): 0 = light on, 1 = light off (found by receiving the remote's light button).
// Every frame carries the remote's whole state: the light button resends the current speed with
// bit 14 flipped. Bits 8-13 stayed 111111 throughout (possibly the dim level). Frames built here
// always send 0 (light on), which fans without a light kit ignore.
//
// ADDR is the DIP code sent switch 4 first (card "0001" goes out as 1000).
// SPEED (2 bits): 11 = off, 10 = high, 01 = medium, 00 = low (confirmed on all three fans).
// Each remote press counts the code down: off -> high -> medium -> low -> off.
// CHECKSUM fit from two addresses; its predicted frames for a third (Greenhouse 1001) work on the real fan.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HB_FRAME_BITS 22

// Pulse timings in microseconds (medians from the captures).
#define HB_T_SHORT_US 365
#define HB_T_LONG_US 735
#define HB_T_GAP_US 9100  // low time after the last bit, replaces that bit's own low

typedef enum {
    HB_SPEED_LOW = 0x0,
    HB_SPEED_MED = 0x1,
    HB_SPEED_HIGH = 0x2,
    HB_SPEED_OFF = 0x3,
} hb_speed_code_t;

// Builds the 22 frame bits as '0'/'1' chars plus a NUL terminator.
// dip_card: the DIP setting as written on the card, switch 1 first, e.g. "0001".
// Returns false on bad input.
bool hb_frame_build(const char *dip_card, hb_speed_code_t speed, char out[HB_FRAME_BITS + 1]);

// Computes the 4-bit checksum over bits 0..17 of a '0'/'1' string.
uint8_t hb_frame_checksum(const char *bits18);

// True if s is exactly 22 chars of '0'/'1'.
bool hb_frame_is_valid_bits(const char *s);

// True if the frame's trailing 4 bits match the computed checksum.
bool hb_frame_checksum_ok(const char *bits22);

// Parses a received frame: checks the fixed bits (0 111 at bits 0-3, 1 at bit 17) and the
// checksum, then returns the DIP setting as written on the card (switch 1 first, e.g. "0001"),
// the speed code and, if light_on is not NULL, the light state from bit 14. Bits 8-13 are not
// checked. Returns false if invalid.
bool hb_frame_parse(const char *bits22, char dip_card[5], hb_speed_code_t *speed, bool *light_on);

#ifdef __cplusplus
}
#endif
