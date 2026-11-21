// Fan speed decisions, kept free of ESP-IDF and Matter so they can be host-tested
// (test/test_fan_logic.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Same numbering as Matter's FanModeEnum Off/Low/Medium/High.
typedef enum {
    HBFAN_OFF = 0,
    HBFAN_LOW = 1,
    HBFAN_MED = 2,
    HBFAN_HIGH = 3,
} hbfan_speed_t;

// Rounds a 0-100 percent to the nearest of off / 33 / 66 / 100.
// 0 = off, 1-49 = low, 50-83 = medium, 84-100 = high.
hbfan_speed_t hbfan_speed_from_percent(uint8_t percent);

// The percent reported back for a speed: 0, 33, 66 or 100.
uint8_t hbfan_percent_for_speed(hbfan_speed_t speed);

// Speed to use when a controller asks for `requested` while the fan is off.
// "On" arrives as High (Apple Home's tile), so High resumes the last non-off speed.
hbfan_speed_t hbfan_resume_speed(hbfan_speed_t requested, hbfan_speed_t last_on);

// True when going from `sent` to `target` needs the high kick-start first
// (starting from off at low or medium).
bool hbfan_needs_kick(hbfan_speed_t sent, hbfan_speed_t target);

#ifdef __cplusplus
}
#endif
