#include "fan_rf.h"

#include <driver/spi_master.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "cc1101.h"
#include "hb_fan_tx.h"
#include "hbfan_config.h"

static const char *TAG = "fan_rf";

// Same wiring as the RF test app (main/main.c, STATUS.md).
#define PIN_SCK 4
#define PIN_MOSI 5
#define PIN_MISO 0
#define PIN_CS 1
#define PIN_GDO0 10
#define CARRIER_HZ 303900000

#define DEBOUNCE_MS 1000  // Home writes every ~250 ms while the slider moves
#define KICK_MS 3000      // high before low/medium when starting from off
#define REPEATS 20        // per command; enough for the Living Room and Bedroom fans in testing

static QueueHandle_t s_queue;
static fan_rf_settled_cb_t s_settled_cb;
static hbfan_speed_t s_sent;
static bool s_radio_ok;

static hb_speed_code_t speed_code(hbfan_speed_t s)
{
    switch (s) {
    case HBFAN_LOW: return HB_SPEED_LOW;
    case HBFAN_MED: return HB_SPEED_MED;
    case HBFAN_HIGH: return HB_SPEED_HIGH;
    default: return HB_SPEED_OFF;
    }
}

static const char *speed_name(hbfan_speed_t s)
{
    static const char *names[] = {"off", "low", "medium", "high"};
    return (s >= HBFAN_OFF && s <= HBFAN_HIGH) ? names[s] : "?";
}

static void transmit(hbfan_speed_t s)
{
    char dip[HBFAN_DIP_LEN + 1] = {0};
    if (hbfan_config_get_dip(dip) != ESP_OK) {
        ESP_LOGE(TAG, "not sending %s: DIP code not set (matter esp hbfan dip <dddd>)", speed_name(s));
        return;
    }
    if (!s_radio_ok) {
        ESP_LOGE(TAG, "not sending %s: CC1101 not available", speed_name(s));
        return;
    }
    esp_err_t err = hb_fan_tx_send(dip, speed_code(s), REPEATS);
    ESP_LOGI(TAG, "sent %s to DIP %s x%d: %s", speed_name(s), dip, REPEATS, esp_err_to_name(err));
    if (err == ESP_OK) {
        s_sent = s;
    }
}

static void rf_task(void *arg)
{
    (void)arg;
    hbfan_speed_t target;
    for (;;) {
        xQueueReceive(s_queue, &target, portMAX_DELAY);
        // Debounce: keep taking newer requests until none arrives for DEBOUNCE_MS.
        while (xQueueReceive(s_queue, &target, pdMS_TO_TICKS(DEBOUNCE_MS)) == pdTRUE) {
        }
        if (s_settled_cb) {
            s_settled_cb(target);
        }
        if (target == s_sent) {
            ESP_LOGI(TAG, "already %s, nothing to send", speed_name(target));
            continue;
        }
        if (hbfan_needs_kick(s_sent, target)) {
            ESP_LOGI(TAG, "kick-start: high for %d ms before %s", KICK_MS, speed_name(target));
            transmit(HBFAN_HIGH);
            hbfan_speed_t newer;
            if (xQueuePeek(s_queue, &newer, pdMS_TO_TICKS(KICK_MS)) == pdTRUE) {
                continue;  // a new request arrived during the kick; handle that one instead
            }
        }
        transmit(target);
    }
}

esp_err_t fan_rf_start(hbfan_speed_t assumed_sent, fan_rf_settled_cb_t settled_cb)
{
    s_sent = assumed_sent;
    s_settled_cb = settled_cb;
    s_queue = xQueueCreate(1, sizeof(hbfan_speed_t));

    const cc1101_config_t radio = {
        .host = SPI2_HOST,
        .pin_sck = PIN_SCK,
        .pin_mosi = PIN_MOSI,
        .pin_miso = PIN_MISO,
        .pin_cs = PIN_CS,
        .freq_hz = CARRIER_HZ,
    };
    esp_err_t err = cc1101_init(&radio);
    if (err == ESP_OK) {
        err = hb_fan_tx_init(PIN_GDO0);
    }
    s_radio_ok = (err == ESP_OK);
    if (s_radio_ok) {
        ESP_LOGI(TAG, "CC1101 ready (VERSION 0x%02x), assuming fan is %s", cc1101_version(), speed_name(assumed_sent));
    } else {
        ESP_LOGE(TAG, "CC1101 init failed: %s", esp_err_to_name(err));
    }
    xTaskCreate(rf_task, "fan_rf", 4096, NULL, 5, NULL);
    return err;
}

void fan_rf_request(hbfan_speed_t target)
{
    if (s_queue) {
        xQueueOverwrite(s_queue, &target);
    }
}
