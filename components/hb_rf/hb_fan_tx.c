#include "hb_fan_tx.h"

#include "cc1101.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "hb_fan_tx";

static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_copy;
static SemaphoreHandle_t s_lock;

esp_err_t hb_fan_tx_init(int gpio_gdo0)
{
    rmt_tx_channel_config_t cfg = {
        .gpio_num = gpio_gdo0,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 1000000,  // 1 tick = 1 us
        .mem_block_symbols = 48,
        .trans_queue_depth = 4,
    };
    ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&cfg, &s_chan), TAG, "rmt channel");

    rmt_copy_encoder_config_t enc = {};
    ESP_RETURN_ON_ERROR(rmt_new_copy_encoder(&enc, &s_copy), TAG, "copy encoder");
    ESP_RETURN_ON_ERROR(rmt_enable(s_chan), TAG, "rmt enable");

    s_lock = xSemaphoreCreateMutex();
    return s_lock ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t hb_fan_tx_send_bits(const char *bits22, int repeats)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;  // hb_fan_tx_init() not run (CC1101 init failed)
    }
    if (!hb_frame_is_valid_bits(bits22) || repeats < 1 || repeats > 100) {
        return ESP_ERR_INVALID_ARG;
    }

    rmt_symbol_word_t sym[HB_FRAME_BITS];
    for (int i = 0; i < HB_FRAME_BITS; i++) {
        int one = bits22[i] == '1';
        sym[i].level0 = 1;
        sym[i].duration0 = one ? HB_T_LONG_US : HB_T_SHORT_US;
        sym[i].level1 = 0;
        sym[i].duration1 = one ? HB_T_SHORT_US : HB_T_LONG_US;
    }
    sym[HB_FRAME_BITS - 1].duration1 = HB_T_GAP_US;

    rmt_transmit_config_t tx = {
        .loop_count = 0,
        .flags.eot_level = 0,
    };

    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = cc1101_tx_begin();
    if (err == ESP_OK) {
        for (int r = 0; r < repeats && err == ESP_OK; r++) {
            err = rmt_transmit(s_chan, s_copy, sym, sizeof(sym), &tx);
        }
        esp_err_t wait = rmt_tx_wait_all_done(s_chan, 2000);
        if (err == ESP_OK) {
            err = wait;
        }
    }
    cc1101_tx_end();
    xSemaphoreGive(s_lock);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "sent %s x%d%s", bits22, repeats, hb_frame_checksum_ok(bits22) ? "" : " (checksum mismatch)");
    }
    return err;
}

esp_err_t hb_fan_tx_send(const char *dip_card, hb_speed_code_t speed, int repeats)
{
    char bits[HB_FRAME_BITS + 1];
    if (!hb_frame_build(dip_card, speed, bits)) {
        return ESP_ERR_INVALID_ARG;
    }
    return hb_fan_tx_send_bits(bits, repeats);
}
