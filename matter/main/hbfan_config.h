// Per-board settings stored in NVS (namespace "hbfan").
#pragma once

#include <stdint.h>

#include <esp_err.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HBFAN_DIP_LEN 4

// Reads the fan's DIP code (4 chars of '0'/'1', as written on the card, switch 1 first).
// Returns ESP_ERR_NVS_NOT_FOUND if it has never been set. Cached after the first read; safe
// from any task.
esp_err_t hbfan_config_get_dip(char out[HBFAN_DIP_LEN + 1]);

// Validates and saves the DIP code.
esp_err_t hbfan_config_set_dip(const char *dip);

// Last non-off speed (1 low, 2 medium, 3 high). Saved and logged only; turning on no longer resumes it.
// Returns ESP_ERR_NVS_NOT_FOUND if never saved.
esp_err_t hbfan_config_get_last_on(uint8_t *speed);
esp_err_t hbfan_config_set_last_on(uint8_t speed);

// Speed the fan was last sent or seen at (0 off .. 3 high), restored at boot without
// transmitting. Written by the RF task whenever it changes. ESP_ERR_NVS_NOT_FOUND if never saved.
esp_err_t hbfan_config_get_state(uint8_t *speed);
esp_err_t hbfan_config_set_state(uint8_t speed);

// Registers the `matter esp hbfan` console command.
void hbfan_config_register_console(void);

#ifdef __cplusplus
}
#endif
