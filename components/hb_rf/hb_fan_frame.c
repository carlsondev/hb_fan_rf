#include "hb_fan_frame.h"

#include <string.h>

static int bit_at(const char *s, int i) { return s[i] == '1' ? 1 : 0; }

static int nibble_at(const char *s, int i)
{
    return (bit_at(s, i) << 3) | (bit_at(s, i + 1) << 2) | (bit_at(s, i + 2) << 1) | bit_at(s, i + 3);
}

uint8_t hb_frame_checksum(const char *bits18)
{
    int total = bit_at(bits18, 0)
              + nibble_at(bits18, 1)
              + nibble_at(bits18, 5)
              + nibble_at(bits18, 9)
              + nibble_at(bits18, 13)
              + 8 * bit_at(bits18, 17)
              + 11;
    return (uint8_t)(total & 0xF);
}

bool hb_frame_is_valid_bits(const char *s)
{
    if (s == NULL || strlen(s) != HB_FRAME_BITS) {
        return false;
    }
    for (int i = 0; i < HB_FRAME_BITS; i++) {
        if (s[i] != '0' && s[i] != '1') {
            return false;
        }
    }
    return true;
}

bool hb_frame_checksum_ok(const char *bits22)
{
    if (!hb_frame_is_valid_bits(bits22)) {
        return false;
    }
    return hb_frame_checksum(bits22) == (uint8_t)nibble_at(bits22, 18);
}

bool hb_frame_build(const char *dip_card, hb_speed_code_t speed, char out[HB_FRAME_BITS + 1])
{
    if (dip_card == NULL || strlen(dip_card) != 4 || (unsigned)speed > 3) {
        return false;
    }
    for (int i = 0; i < 4; i++) {
        if (dip_card[i] != '0' && dip_card[i] != '1') {
            return false;
        }
    }

    // bits 0-3: fixed 0111
    memcpy(out, "0111", 4);
    // bits 4-7: DIP, switch 4 first
    for (int i = 0; i < 4; i++) {
        out[4 + i] = dip_card[3 - i];
    }
    // bits 8-13: 111111 as in every capture (possibly the light's dim level)
    memcpy(out + 8, "111111", 6);
    // bit 14: light, 0 = on (ignored by fans without a light kit); bits 15-16: speed; bit 17: 1
    out[14] = '0';
    out[15] = (speed & 0x2) ? '1' : '0';
    out[16] = (speed & 0x1) ? '1' : '0';
    out[17] = '1';

    uint8_t c = hb_frame_checksum(out);
    for (int i = 0; i < 4; i++) {
        out[18 + i] = (c & (0x8 >> i)) ? '1' : '0';
    }
    out[HB_FRAME_BITS] = '\0';
    return true;
}

bool hb_frame_parse(const char *bits22, char dip_card[5], hb_speed_code_t *speed, bool *light_on)
{
    if (!hb_frame_checksum_ok(bits22)) {
        return false;
    }
    if (memcmp(bits22, "0111", 4) != 0 || bits22[17] != '1') {
        return false;
    }
    // bits 4-7 carry the DIP switches in reverse order (switch 4 first)
    for (int i = 0; i < 4; i++) {
        dip_card[i] = bits22[7 - i];
    }
    dip_card[4] = '\0';
    *speed = (hb_speed_code_t)((bit_at(bits22, 15) << 1) | bit_at(bits22, 16));
    if (light_on != NULL) {
        *light_on = bits22[14] == '0';
    }
    return true;
}
