#include "hbfan_config.h"

#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_matter_console.h>
#include <freertos/FreeRTOS.h>
#include <esp_timer.h>
#include <nvs.h>
#include <stdlib.h>

#include "evlog.h"

static const char *TAG = "hbfan_config";
static const char *NVS_NAMESPACE = "hbfan";
static const char *KEY_DIP = "dip";
static const char *KEY_LAST_ON = "last_on";
static const char *KEY_STATE = "state";

// The DIP code is read on every send and every remote burst (RF task) and set from the console
// task, so keep a copy instead of opening NVS each time.
static portMUX_TYPE s_dip_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_dip_cache[HBFAN_DIP_LEN + 1];
static bool s_dip_cached;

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
    taskENTER_CRITICAL(&s_dip_mux);
    bool cached = s_dip_cached;
    if (cached) {
        memcpy(out, s_dip_cache, sizeof(s_dip_cache));
    }
    taskEXIT_CRITICAL(&s_dip_mux);
    if (cached) {
        return ESP_OK;
    }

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
    if (err == ESP_OK) {
        taskENTER_CRITICAL(&s_dip_mux);
        memcpy(s_dip_cache, out, sizeof(s_dip_cache));
        s_dip_cached = true;
        taskEXIT_CRITICAL(&s_dip_mux);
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
    taskENTER_CRITICAL(&s_dip_mux);
    if (err == ESP_OK) {
        memcpy(s_dip_cache, dip, sizeof(s_dip_cache));
        s_dip_cached = true;
    } else {
        s_dip_cached = false;  // unknown what NVS holds now; re-read next time
    }
    taskEXIT_CRITICAL(&s_dip_mux);
    return err;
}

static esp_err_t get_u8(const char *key, uint8_t *v)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_get_u8(h, key, v);
    nvs_close(h);
    return err;
}

static esp_err_t set_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(h, key, v);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t hbfan_config_get_last_on(uint8_t *speed) { return get_u8(KEY_LAST_ON, speed); }
esp_err_t hbfan_config_set_last_on(uint8_t speed) { return set_u8(KEY_LAST_ON, speed); }

esp_err_t hbfan_config_get_state(uint8_t *speed)
{
    esp_err_t err = get_u8(KEY_STATE, speed);
    if (err == ESP_OK && *speed > 3) {
        return ESP_ERR_INVALID_STATE;
    }
    return err;
}

esp_err_t hbfan_config_set_state(uint8_t speed) { return set_u8(KEY_STATE, speed); }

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
        uint8_t state = 0;
        if (hbfan_config_get_state(&state) == ESP_OK) {
            printf("fan state: %u (0 off, 1 low, 2 medium, 3 high)\n", state);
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
    if (argc >= 1 && strcmp(argv[0], "log") == 0) {
        if (argc == 2 && strcmp(argv[1], "clear") == 0) {
            evlog_clear();
            printf("event log cleared\n");
            return ESP_OK;
        }
        int n = 100;
        if (argc == 2 && strcmp(argv[1], "all") == 0) {
            n = 0;
        } else if (argc == 2) {
            char *end = nullptr;
            long v = strtol(argv[1], &end, 10);
            if (end == argv[1] || *end != '\0' || v < 1 || v > 100000) {
                printf("usage: matter esp hbfan log [n|all] (n = number of newest records)\n");
                return ESP_ERR_INVALID_ARG;
            }
            n = (int)v;
        }
        evlog_dump(n);
        return ESP_OK;
    }
    if (argc == 1 && strcmp(argv[0], "now") == 0) {
        // Note the real time when running this to map the log's boot/uptime stamps to wall time.
        printf("boot %lu, uptime %.3f s\n", (unsigned long)evlog_boot(), esp_timer_get_time() / 1e6);
        return ESP_OK;
    }
    printf("usage: matter esp hbfan [dip <dddd> | log [n|all] | log clear | now]\n");
    return ESP_ERR_INVALID_ARG;
}

void hbfan_config_register_console(void)
{
    static const esp_matter::console::command_t cmd = {
        .name = "hbfan",
        .description = "Fan settings and event log. Usage: matter esp hbfan [dip <dddd> | log [n|all] | log clear | now]",
        .handler = hbfan_console_handler,
    };
    if (esp_matter::console::add_commands(&cmd, 1) != ESP_OK) {
        ESP_LOGE(TAG, "failed to register console command");
    }
}
