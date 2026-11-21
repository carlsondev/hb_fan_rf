// Host test: gcc -I../components/hb_rf/include ../components/hb_rf/hb_fan_frame.c test_frame.c -o test_frame
// Checks the frame builder against the frames decoded from the Flipper captures.
// Capture file names (Living_low.sub etc.) predate the confirmed speed map: the "low" file is off,
// "med1" is low, "med2" is medium.
#include <stdio.h>
#include <string.h>

#include "hb_fan_frame.h"

typedef struct {
    const char *name;
    const char *dip;
    hb_speed_code_t speed;
    const char *captured;
} vec_t;

static const vec_t k_vecs[] = {
    {"Living off", "0001", HB_SPEED_OFF, "0111100011111101111101"},
    {"Living low", "0001", HB_SPEED_LOW, "0111100011111100011010"},
    {"Living med", "0001", HB_SPEED_MED, "0111100011111100111011"},
    {"Living high", "0001", HB_SPEED_HIGH, "0111100011111101011100"},
    {"Bed off", "1100", HB_SPEED_OFF, "0111001111111101110010"},
    {"Bed low", "1100", HB_SPEED_LOW, "0111001111111100011111"},
    {"Bed med", "1100", HB_SPEED_MED, "0111001111111100110000"},
    {"Bed high", "1100", HB_SPEED_HIGH, "0111001111111101010001"},
};

int main(void)
{
    int fails = 0;
    char out[HB_FRAME_BITS + 1];
    for (size_t i = 0; i < sizeof(k_vecs) / sizeof(k_vecs[0]); i++) {
        const vec_t *v = &k_vecs[i];
        hb_frame_build(v->dip, v->speed, out);
        int ok = strcmp(out, v->captured) == 0 && hb_frame_checksum_ok(v->captured);
        printf("%-12s %s %s\n", v->name, out, ok ? "PASS" : "FAIL");
        fails += !ok;
    }
    const char *codes[] = {"00", "01", "10", "11"};
    for (int s = 0; s < 4; s++) {
        hb_frame_build("1001", (hb_speed_code_t)s, out);
        printf("Greenhouse %s  %s (predicted)\n", codes[s], out);
    }
    printf("%s\n", fails ? "SOME TESTS FAILED" : "all captures match");
    return fails ? 1 : 0;
}
