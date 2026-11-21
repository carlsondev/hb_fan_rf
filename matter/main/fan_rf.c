#include "fan_rf.h"

#include <string.h>

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "cc1101.h"
#include "hb_fan_frame.h"
#include "hb_fan_rx_decode.h"
#include "hb_fan_tx.h"
#include "hbfan_config.h"

static const char *TAG = "fan_rf";

// Same wiring as the RF test app (main/main.c, STATUS.md).
#define PIN_SCK 4
#define PIN_MOSI 5
#define PIN_MISO 0
#define PIN_CS 1
#define PIN_GDO0 10
#define PIN_GDO2 11
#define CARRIER_HZ 303900000

#define POLL_MS 10
#define DEBOUNCE_MS 1000       // Home writes every ~250 ms while the slider moves
#define KICK_MS 3000           // high before low/medium when starting from off
#define REPEATS 20             // per command; enough for the Living Room and Bedroom fans in testing
#define REMOTE_QUIET_MS 300    // a remote press is over once no frame has arrived for this long
#define REMOTE_MIN_FRAMES 2    // identical frames needed before a press counts
#define RING_LEN 1024

// ---- receive: GDO2 edges -> pulse ring (ISR) -> decoder (task) ----

typedef struct {
    uint32_t dur_us;
    uint8_t level;  // level that lasted dur_us
} pulse_t;

static pulse_t s_ring[RING_LEN];
static volatile uint32_t s_head;  // written by the ISR
static volatile uint32_t s_tail;  // written by the task
static volatile uint32_t s_overflow;
static int64_t s_last_edge_us;
static int s_last_level;

static void IRAM_ATTR gdo2_isr(void *arg)
{
    (void)arg;
    int64_t now = esp_timer_get_time();
    int level = gpio_get_level(PIN_GDO2);
    if (level == s_last_level) {
        return;
    }
    int64_t d = now - s_last_edge_us;
    uint32_t next = (s_head + 1) % RING_LEN;
    if (next == s_tail) {
        s_overflow++;
    } else {
        s_ring[s_head].dur_us = d > 0xFFFFFFFF ? 0xFFFFFFFF : (uint32_t)d;
        s_ring[s_head].level = (uint8_t)s_last_level;
        s_head = next;
    }
    s_last_edge_us = now;
    s_last_level = level;
}

// ---- task state (RF task only) ----

static QueueHandle_t s_queue;
static fan_rf_settled_cb_t s_settled_cb;
static fan_rf_remote_cb_t s_remote_cb;
static hbfan_speed_t s_sent;
static bool s_radio_ok;
static bool s_rx_ok;
static hb_rx_decoder_t s_dec;

static const char *speed_name(hbfan_speed_t s)
{
    static const char *names[] = {"off", "low", "medium", "high"};
    return (s >= HBFAN_OFF && s <= HBFAN_HIGH) ? names[s] : "?";
}

static hb_speed_code_t speed_code(hbfan_speed_t s)
{
    switch (s) {
    case HBFAN_LOW: return HB_SPEED_LOW;
    case HBFAN_MED: return HB_SPEED_MED;
    case HBFAN_HIGH: return HB_SPEED_HIGH;
    default: return HB_SPEED_OFF;
    }
}

static hbfan_speed_t speed_from_code(hb_speed_code_t c)
{
    switch (c) {
    case HB_SPEED_LOW: return HBFAN_LOW;
    case HB_SPEED_MED: return HBFAN_MED;
    case HB_SPEED_HIGH: return HBFAN_HIGH;
    default: return HBFAN_OFF;
    }
}

static void rx_start(void)
{
    if (!s_rx_ok) {
        return;
    }
    hb_rx_decoder_reset(&s_dec);
    s_tail = s_head;
    s_last_edge_us = esp_timer_get_time();
    s_last_level = gpio_get_level(PIN_GDO2);
    if (cc1101_rx_begin() == ESP_OK) {
        gpio_intr_enable(PIN_GDO2);
    } else {
        ESP_LOGW(TAG, "could not enter RX; remote presses will be missed until the next send");
    }
}

static void rx_stop(void)
{
    if (s_rx_ok) {
        gpio_intr_disable(PIN_GDO2);
    }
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
    rx_stop();  // the radio can't listen while it transmits
    esp_err_t err = hb_fan_tx_send(dip, speed_code(s), REPEATS);
    ESP_LOGI(TAG, "sent %s to DIP %s x%d: %s", speed_name(s), dip, REPEATS, esp_err_to_name(err));
    if (err == ESP_OK) {
        s_sent = s;
    }
    rx_start();
}

// Remote press tracking: frames with the same bits arriving close together are one press.
typedef struct {
    char bits[HB_FRAME_BITS + 1];
    int frames;
    int64_t last_us;
} burst_t;

static void drain_rx(burst_t *b)
{
    while (s_tail != s_head) {
        pulse_t p = s_ring[s_tail];
        s_tail = (s_tail + 1) % RING_LEN;
        if (!hb_rx_decoder_feed(&s_dec, p.level, p.dur_us)) {
            continue;
        }
        char dip[5];
        hb_speed_code_t code;
        if (!hb_frame_parse(s_dec.bits, dip, &code, NULL)) {
            continue;
        }
        if (b->frames > 0 && strcmp(b->bits, s_dec.bits) == 0) {
            b->frames++;
        } else {
            // A different frame: the newest press wins.
            memcpy(b->bits, s_dec.bits, sizeof(b->bits));
            b->frames = 1;
        }
        b->last_us = esp_timer_get_time();
    }
}

// Returns true if the finished burst was a press of this fan's remote (and reports it).
static bool finish_burst(burst_t *b)
{
    char dip[5];
    hb_speed_code_t code;
    bool used = false;
    if (b->frames < REMOTE_MIN_FRAMES) {
        ESP_LOGI(TAG, "remote: ignored a fragment (%d frame)", b->frames);
    } else if (!hb_frame_parse(b->bits, dip, &code, NULL)) {
        // cannot happen: only parsed frames are stored
    } else {
        char mine[HBFAN_DIP_LEN + 1] = {0};
        if (hbfan_config_get_dip(mine) != ESP_OK || strcmp(dip, mine) != 0) {
            ESP_LOGI(TAG, "remote: DIP %s is another fan, ignored", dip);
        } else {
            hbfan_speed_t s = speed_from_code(code);
            ESP_LOGI(TAG, "remote: fan %s (%d frames), updating Home without re-sending", speed_name(s), b->frames);
            s_sent = s;  // the fan most likely followed its remote; no transmission
            if (s_remote_cb) {
                s_remote_cb(s);
            }
            used = true;
        }
    }
    b->frames = 0;
    return used;
}

static void rf_task(void *arg)
{
    (void)arg;
    burst_t burst = {0};
    bool have_request = false;
    hbfan_speed_t request = HBFAN_OFF;
    int64_t request_us = 0;
    bool kicking = false;
    hbfan_speed_t kick_target = HBFAN_OFF;
    int64_t kick_until_us = 0;

    rx_start();
    for (;;) {
        hbfan_speed_t t;
        if (xQueueReceive(s_queue, &t, pdMS_TO_TICKS(POLL_MS)) == pdTRUE) {
            request = t;
            have_request = true;
            request_us = esp_timer_get_time();
            kicking = false;  // a newer request replaces a kick in progress
        }

        drain_rx(&burst);
        int64_t now = esp_timer_get_time();

        if (burst.frames > 0 && now - burst.last_us > REMOTE_QUIET_MS * 1000LL) {
            if (finish_burst(&burst) && (have_request || kicking)) {
                ESP_LOGI(TAG, "remote press overrides the pending app request");
                have_request = false;
                kicking = false;
            }
        }

        if (have_request && now - request_us >= DEBOUNCE_MS * 1000LL) {
            have_request = false;
            if (s_settled_cb) {
                s_settled_cb(request);
            }
            if (request == s_sent) {
                ESP_LOGI(TAG, "already %s, nothing to send", speed_name(request));
            } else if (hbfan_needs_kick(s_sent, request)) {
                ESP_LOGI(TAG, "kick-start: high for %d ms before %s", KICK_MS, speed_name(request));
                transmit(HBFAN_HIGH);
                kicking = true;
                kick_target = request;
                kick_until_us = esp_timer_get_time() + KICK_MS * 1000LL;
            } else {
                transmit(request);
            }
        }

        if (kicking && esp_timer_get_time() >= kick_until_us) {
            kicking = false;
            transmit(kick_target);
        }
    }
}

static bool gdo2_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_GDO2,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    if (gpio_config(&io) != ESP_OK) {
        return false;
    }
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {  // INVALID_STATE: already installed (button driver)
        ESP_LOGE(TAG, "gpio isr service: %s", esp_err_to_name(err));
        return false;
    }
    if (gpio_isr_handler_add(PIN_GDO2, gdo2_isr, NULL) != ESP_OK) {
        return false;
    }
    gpio_intr_disable(PIN_GDO2);
    return true;
}

esp_err_t fan_rf_start(hbfan_speed_t assumed_sent, fan_rf_settled_cb_t settled_cb, fan_rf_remote_cb_t remote_cb)
{
    s_sent = assumed_sent;
    s_settled_cb = settled_cb;
    s_remote_cb = remote_cb;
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
        s_rx_ok = gdo2_init();
        ESP_LOGI(TAG, "CC1101 ready (VERSION 0x%02x), assuming fan is %s, remote receive %s", cc1101_version(),
                 speed_name(assumed_sent), s_rx_ok ? "on" : "OFF (GDO2 setup failed)");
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
