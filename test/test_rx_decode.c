// Host test for the receive decoder: feeds the raw pulse timings from the Flipper captures
// (flipper_sub_files/*.sub, which include receiver noise before the remote's frames) through
// hb_rx_decoder_feed() and checks that the expected frame comes out, parses, and repeats.
//   gcc -Wall -Wextra -Werror -I../components/hb_rf/include ../components/hb_rf/hb_fan_frame.c
//       ../components/hb_rf/hb_fan_rx_decode.c test_rx_decode.c -o test_rx_decode
// (one command; no trailing backslash here, since a backslash at the end of a // comment line
// trips -Wcomment)
//   ./test_rx_decode ../flipper_sub_files
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hb_fan_frame.h"
#include "hb_fan_rx_decode.h"

typedef struct {
    const char *file;
    const char *frame;
    const char *dip;
    hb_speed_code_t speed;
} expect_t;

// Capture file names predate the confirmed speed map (see test_frame.c).
static const expect_t k_expect[] = {
    {"Living_low.sub", "0111100011111101111101", "0001", HB_SPEED_OFF},
    {"Living_med1.sub", "0111100011111100011010", "0001", HB_SPEED_LOW},
    {"Living_med2.sub", "0111100011111100111011", "0001", HB_SPEED_MED},
    {"Living_fan_top.sub", "0111100011111101011100", "0001", HB_SPEED_HIGH},
    {"Bed_low.sub", "0111001111111101110010", "1100", HB_SPEED_OFF},
    {"Bed_med1.sub", "0111001111111100011111", "1100", HB_SPEED_LOW},
    {"Bed_med2.sub", "0111001111111100110000", "1100", HB_SPEED_MED},
    {"Bed_high.sub", "0111001111111101010001", "1100", HB_SPEED_HIGH},
};

// Reads RAW_Data values (positive = carrier on, negative = off) and merges same-sign runs.
static int load(const char *path, long **out)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        return -1;
    }
    size_t cap = 4096, n = 0;
    long *v = malloc(cap * sizeof(long));
    char line[16384];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "RAW_Data:", 9) != 0) {
            continue;
        }
        char *p = line + 9;
        char *end;
        for (long x = strtol(p, &end, 10); end != p; x = strtol(p, &end, 10)) {
            p = end;
            if (n > 0 && (x > 0) == (v[n - 1] > 0)) {
                v[n - 1] += x;
            } else {
                if (n == cap) {
                    cap *= 2;
                    v = realloc(v, cap * sizeof(long));
                }
                v[n++] = x;
            }
        }
    }
    fclose(f);
    *out = v;
    return (int)n;
}

// Frames received live from the Living Room remote with the CC1101 (rx command): fan presses
// with the light off (bit 14 = 1) and a light press. All must parse with the right fields.
static const struct {
    const char *bits;
    hb_speed_code_t speed;
    bool light_on;
} k_live[] = {
    {"0111100011111111110001", HB_SPEED_OFF, false},
    {"0111100011111111010000", HB_SPEED_HIGH, false},
    {"0111100011111110111111", HB_SPEED_MED, false},
    {"0111100011111110011110", HB_SPEED_LOW, false},
    {"0111100011111100011010", HB_SPEED_LOW, true},
};

static int check_live(void)
{
    int fails = 0;
    for (size_t i = 0; i < sizeof(k_live) / sizeof(k_live[0]); i++) {
        char dip[5];
        hb_speed_code_t speed;
        bool light_on;
        int ok = hb_frame_parse(k_live[i].bits, dip, &speed, &light_on) && strcmp(dip, "0001") == 0 &&
                 speed == k_live[i].speed && light_on == k_live[i].light_on;
        printf("live %s  %s\n", k_live[i].bits, ok ? "PASS" : "FAIL");
        fails += !ok;
    }
    // A corrupted bit must fail the checksum.
    int ok = !hb_frame_parse("0111100011111111010001", (char[5]){0}, &(hb_speed_code_t){0}, NULL);
    printf("live corrupted frame rejected  %s\n", ok ? "PASS" : "FAIL");
    return fails + !ok;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "../flipper_sub_files";
    int fails = check_live();
    for (size_t i = 0; i < sizeof(k_expect) / sizeof(k_expect[0]); i++) {
        const expect_t *e = &k_expect[i];
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", dir, e->file);
        long *v;
        int n = load(path, &v);
        if (n < 0) {
            printf("%-20s cannot open %s FAIL\n", e->file, path);
            fails++;
            continue;
        }
        hb_rx_decoder_t d;
        hb_rx_decoder_reset(&d);
        int candidates = 0, valid = 0, match = 0, wrong = 0;
        for (int k = 0; k < n; k++) {
            int level = v[k] > 0;
            unsigned long dur = (unsigned long)(v[k] > 0 ? v[k] : -v[k]);
            if (hb_rx_decoder_feed(&d, level, dur > 0xFFFFFFFFUL ? 0xFFFFFFFFU : (uint32_t)dur)) {
                candidates++;
                char dip[5];
                hb_speed_code_t speed;
                if (hb_frame_parse(d.bits, dip, &speed, NULL)) {
                    valid++;
                    if (strcmp(d.bits, e->frame) == 0 && strcmp(dip, e->dip) == 0 && speed == e->speed) {
                        match++;
                    } else {
                        wrong++;
                        printf("  unexpected valid frame %s\n", d.bits);
                    }
                }
            }
        }
        free(v);
        // Every capture held ~47 repeats; require plenty, and no valid-but-wrong frames.
        int ok = match >= 20 && wrong == 0;
        printf("%-20s %d candidates, %d valid, %d match %s\n", e->file, candidates, valid, match, ok ? "PASS" : "FAIL");
        fails += !ok;
    }
    printf("%s\n", fails ? "FAILURES" : "all captures decode");
    return fails != 0;
}
