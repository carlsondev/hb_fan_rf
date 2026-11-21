// Per-board settings stored in NVS (namespace "hbfan").
#pragma once

#include <esp_err.h>

#define HBFAN_DIP_LEN 4

// Reads the fan's DIP code (4 chars of '0'/'1', as written on the card, switch 1 first).
// Returns ESP_ERR_NVS_NOT_FOUND if it has never been set.
esp_err_t hbfan_config_get_dip(char out[HBFAN_DIP_LEN + 1]);

// Validates and saves the DIP code.
esp_err_t hbfan_config_set_dip(const char *dip);

// Registers the `matter esp hbfan` console command.
void hbfan_config_register_console(void);
