#include "hbfan_config.h"

#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_matter_console.h>
#include <nvs.h>

static const char *TAG = "hbfan_config";
static const char *NVS_NAMESPACE = "hbfan";
static const char *KEY_DIP = "dip";
static const char *KEY_LAST_ON = "last_on";

static bool dip_is_valid(const char *dip)
{
    if (dip == nullptr || strlen(dip) != HBFAN_DIP_LEN) {
        return false;
    }
    for (int i = 0; i < HBFAN_DIP_LEN; i++) {
        if (dip[i] != '0' && dip[i] != '1') {
            return false;
        }
    }
    return true;
}

esp_err_t hbfan_config_get_dip(char out[HBFAN_DIP_LEN + 1])
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    size_t len = HBFAN_DIP_LEN + 1;
    err = nvs_get_str(h, KEY_DIP, out, &len);
    nvs_close(h);
    if (err == ESP_OK && !dip_is_valid(out)) {
        return ESP_ERR_INVALID_STATE;
    }
    return err;
}

esp_err_t hbfan_config_set_dip(const char *dip)
{
    if (!dip_is_valid(dip)) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, KEY_DIP, dip);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t hbfan_config_get_last_on(uint8_t *speed)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_get_u8(h, KEY_LAST_ON, speed);
    nvs_close(h);
    return err;
}

esp_err_t hbfan_config_set_last_on(uint8_t speed)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(h, KEY_LAST_ON, speed);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

// Commands added with add_commands() live under `matter esp`:
// `matter esp hbfan`            show settings
// `matter esp hbfan dip <dddd>` set the DIP code, e.g. `matter esp hbfan dip 0001`
static esp_err_t hbfan_console_handler(int argc, char **argv)
{
    if (argc == 0) {
        char dip[HBFAN_DIP_LEN + 1] = {};
        esp_err_t err = hbfan_config_get_dip(dip);
        printf("dip: %s\n", err == ESP_OK ? dip : "(not set)");
        uint8_t last_on = 0;
        if (hbfan_config_get_last_on(&last_on) == ESP_OK) {
            printf("last speed: %u (1 low, 2 medium, 3 high)\n", last_on);
        } else {
            printf("last speed: (none saved, turn-on uses high)\n");
        }
        return ESP_OK;
    }
    if (argc == 2 && strcmp(argv[0], "dip") == 0) {
        esp_err_t err = hbfan_config_set_dip(argv[1]);
        if (err == ESP_ERR_INVALID_ARG) {
            printf("DIP code must be 4 digits of 0/1, switch 1 first, e.g. 0001\n");
            return err;
        }
        if (err != ESP_OK) {
            printf("failed to save: %s\n", esp_err_to_name(err));
            return err;
        }
        printf("dip: %s (saved)\n", argv[1]);
        return ESP_OK;
    }
    printf("usage: matter esp hbfan [dip <dddd>]\n");
    return ESP_ERR_INVALID_ARG;
}

void hbfan_config_register_console(void)
{
    static const esp_matter::console::command_t cmd = {
        .name = "hbfan",
        .description = "Fan settings. Usage: matter esp hbfan [dip <dddd>]",
        .handler = hbfan_console_handler,
    };
    if (esp_matter::console::add_commands(&cmd, 1) != ESP_OK) {
        ESP_LOGE(TAG, "failed to register console command");
    }
}
