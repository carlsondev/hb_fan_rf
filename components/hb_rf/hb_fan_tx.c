#include "hb_fan_tx.h"

#include "cc1101.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "hb_fan_tx";

static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_copy;
static bool s_ready;
// Read by the RMT driver while transactions are queued, so it must outlive the call that
// queued them. Guarded by cc1101_lock().
static rmt_symbol_word_t s_sym[HB_FRAME_BITS];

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
    s_ready = true;
    return ESP_OK;
}

esp_err_t hb_fan_tx_send_bits(const char *bits22, int repeats)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;  // hb_fan_tx_init() not run (CC1101 init failed)
    }
    if (!hb_frame_is_valid_bits(bits22) || repeats < 1 || repeats > 100) {
        return ESP_ERR_INVALID_ARG;
    }

    rmt_transmit_config_t tx = {
        .loop_count = 0,
        .flags.eot_level = 0,
    };

    // The whole transmission holds the radio lock, so no other task strobes the CC1101 out of TX.
    cc1101_lock();
    for (int i = 0; i < HB_FRAME_BITS; i++) {
        int one = bits22[i] == '1';
        s_sym[i].level0 = 1;
        s_sym[i].duration0 = one ? HB_T_LONG_US : HB_T_SHORT_US;
        s_sym[i].level1 = 0;
        s_sym[i].duration1 = one ? HB_T_SHORT_US : HB_T_LONG_US;
    }
    s_sym[HB_FRAME_BITS - 1].duration1 = HB_T_GAP_US;

    esp_err_t err = cc1101_tx_begin();
    if (err == ESP_OK) {
        for (int r = 0; r < repeats && err == ESP_OK; r++) {
            err = rmt_transmit(s_chan, s_copy, s_sym, sizeof(s_sym), &tx);
        }
        // At most trans_queue_depth frames (~34 ms each) are still queued here.
        esp_err_t wait = rmt_tx_wait_all_done(s_chan, 1000);
        if (wait != ESP_OK) {
            // Stop the channel (drops anything still queued) so the RMT is idle, GDO0 low and
            // nothing references s_sym before the radio leaves TX.
            ESP_LOGE(TAG, "RMT did not finish (%s); resetting the channel", esp_err_to_name(wait));
            rmt_disable(s_chan);
            rmt_enable(s_chan);
        }
        if (err == ESP_OK) {
            err = wait;
        }
    }
    cc1101_tx_end();
    cc1101_unlock();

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
