// Sends Harbor Breeze frames: RMT drives CC1101 GDO0 while the CC1101 is in TX.
#pragma once

#include "esp_err.h"
#include "hb_fan_frame.h"

#ifdef __cplusplus
extern "C" {
#endif

// gpio_gdo0: ESP32 GPIO wired to CC1101 GDO0. Call after cc1101_init().
esp_err_t hb_fan_tx_init(int gpio_gdo0);

// Sends a 22-bit '0'/'1' frame `repeats` times back to back (the remote sends ~10+ while pressed).
esp_err_t hb_fan_tx_send_bits(const char *bits22, int repeats);

// Builds a frame from the DIP card value and speed code, then sends it.
esp_err_t hb_fan_tx_send(const char *dip_card, hb_speed_code_t speed, int repeats);

#ifdef __cplusplus
}
#endif
