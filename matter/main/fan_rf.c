#include "fan_rf.h"

#include <string.h>

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <hal/gpio_ll.h>
#include <nvs.h>
#include <soc/gpio_struct.h>

#include "cc1101.h"
#include "evlog.h"
#include "hb_board_pins.h"
#include "hb_fan_frame.h"
#include "hb_fan_rx_decode.h"
#include "hb_fan_tx.h"
#include "hbfan_config.h"

static const char *TAG = "fan_rf";

#define PIN_GDO2 HB_PIN_GDO2

#define POLL_MS 10
#define DEBOUNCE_MS 1000       // Home writes every ~250 ms while the slider moves
#define KICK_MS 3000           // high before low/medium when starting from off
#define REPEATS 20             // per command; enough for the Living Room and Bedroom fans in testing
#define REMOTE_QUIET_MS 300    // a remote press is over once no frame has arrived for this long
#define REMOTE_MIN_FRAMES 2    // identical frames needed before a press counts
#define RETRY_MS 2000          // wait before retrying a failed send
#define MAX_ATTEMPTS 3         // sends per step before giving up and reverting Home
#define HEALTH_MS 10000        // how often the idle radio's configuration is checked
#define RECAL_MS (5 * 60 * 1000)  // re-enter RX (auto-calibrates the synthesizer) this often when idle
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

// Registered on an IRAM GPIO ISR service, so it keeps running (and timestamping) while flash is
// busy with NVS writes. Everything it touches is IRAM or DRAM: gpio_get_level() is not.
static void IRAM_ATTR gdo2_isr(void *arg)
{
    (void)arg;
    int64_t now = esp_timer_get_time();
    int level = gpio_ll_get_level(&GPIO, PIN_GDO2);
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

// ---- task state (RF task only, except where noted) ----

static QueueHandle_t s_queue;
static fan_rf_settled_cb_t s_settled_cb;
static fan_rf_report_cb_t s_report_cb;
static hbfan_speed_t s_sent;
static hbfan_speed_t s_saved = (hbfan_speed_t)-1;  // last value written to NVS
static bool s_spi_ok;    // cc1101_init() got as far as the SPI device (restore is possible)
static bool s_radio_ok;  // radio configured and transmitter ready
static bool s_tx_inited; // hb_fan_tx_init() done (it must run only once)
static bool s_rx_ok;
static bool s_rx_listening;  // RX entered and the GDO2 interrupt on
static hb_rx_decoder_t s_dec;
static int64_t s_rx_since_us;
static esp_err_t s_last_recover_err = ESP_OK;  // last radio_recover() result written to the log
// RF task liveness in ms (0 = never ran), read by the heartbeat task. 32 bits so the read is
// atomic; unsigned subtraction handles the wrap after 49 days.
static volatile uint32_t s_last_loop_ms;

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

// Records what the fan is believed to be doing, and keeps it in NVS for the next boot.
static void set_sent(hbfan_speed_t s)
{
    s_sent = s;
    if (s != s_saved && hbfan_config_set_state((uint8_t)s) == ESP_OK) {
        s_saved = s;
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
    // ESP_INTR_FLAG_IRAM: see gdo2_isr(). If another component installed the service first
    // without it, edges are only delayed (not lost) during flash writes.
    esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "GPIO ISR service already installed; GDO2 edges may be late during flash writes");
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "gpio isr service: %s", esp_err_to_name(err));
        return false;
    }
    if (gpio_isr_handler_add(PIN_GDO2, gdo2_isr, NULL) != ESP_OK) {
        return false;
    }
    gpio_intr_disable(PIN_GDO2);
    return true;
}

static void rx_stop(void)
{
    if (s_rx_ok) {
        gpio_intr_disable(PIN_GDO2);
    }
    s_rx_listening = false;
}

// Enters RX (SIDLE -> SRX, which also recalibrates the synthesizer) and starts decoding afresh.
static void rx_start(void)
{
    if (!s_rx_ok || !s_radio_ok) {
        return;
    }
    gpio_intr_disable(PIN_GDO2);
    hb_rx_decoder_reset(&s_dec);
    s_tail = s_head;
    s_last_edge_us = esp_timer_get_time();
    s_last_level = gpio_get_level(PIN_GDO2);
    s_rx_since_us = s_last_edge_us;
    s_rx_listening = false;
    if (cc1101_rx_begin() == ESP_OK) {
        gpio_intr_enable(PIN_GDO2);
        s_rx_listening = true;
    } else {
        ESP_LOGW(TAG, "could not enter RX; will retry at the next radio check");
    }
}

// Brings the radio back after a chip reset, or after it was missing at boot. Returns true if
// the radio is usable afterwards.
static bool radio_recover(void)
{
    if (!s_spi_ok) {
        return false;  // the SPI bus itself failed at boot; nothing to retry
    }
    rx_stop();
    esp_err_t err = cc1101_restore();
    if (err == ESP_OK && !s_tx_inited) {
        err = hb_fan_tx_init(HB_PIN_GDO0);
        s_tx_inited = (err == ESP_OK);
        if (s_tx_inited) {
            s_rx_ok = gdo2_init();
        }
    }
    bool was_ok = s_radio_ok;
    s_radio_ok = (err == ESP_OK);
    if (s_radio_ok != was_ok || !s_radio_ok) {
        ESP_LOGW(TAG, "radio recovery: %s", esp_err_to_name(err));
    }
    // While the radio stays down this runs every 10 s; log only changes so the ring keeps its
    // history (the heartbeat shows radio DOWN meanwhile). A recovery from a detected chip reset
    // (was_ok) is always logged.
    if (was_ok || s_radio_ok != was_ok || err != s_last_recover_err) {
        evlog_add(EV_RADIO_RECOVER, s_radio_ok ? 1 : 0, (uint32_t)err);
        s_last_recover_err = err;
    }
    rx_start();
    return s_radio_ok;
}

typedef enum {
    SEND_OK,
    SEND_RETRY,    // radio error; worth another try
    SEND_GIVE_UP,  // no DIP code or no radio; retrying will not help
} send_result_t;

static send_result_t transmit(hbfan_speed_t s, int attempt)
{
    char dip[HBFAN_DIP_LEN + 1] = {0};
    if (hbfan_config_get_dip(dip) != ESP_OK) {
        ESP_LOGE(TAG, "not sending %s: DIP code not set (matter esp hbfan dip <dddd>)", speed_name(s));
        evlog_add(EV_SEND, (uint8_t)s, (uint32_t)ESP_ERR_NVS_NOT_FOUND | ((uint32_t)attempt << 24));
        return SEND_GIVE_UP;
    }
    if (!s_radio_ok && !radio_recover()) {
        ESP_LOGE(TAG, "not sending %s: CC1101 not available", speed_name(s));
        evlog_add(EV_SEND, (uint8_t)s, (uint32_t)ESP_ERR_INVALID_STATE | ((uint32_t)attempt << 24));
        return s_spi_ok ? SEND_RETRY : SEND_GIVE_UP;
    }
    rx_stop();  // the radio can't listen while it transmits
    esp_err_t err = hb_fan_tx_send(dip, speed_code(s), REPEATS);
    ESP_LOGI(TAG, "sent %s to DIP %s x%d: %s", speed_name(s), dip, REPEATS, esp_err_to_name(err));
    evlog_add(EV_SEND, (uint8_t)s, ((uint32_t)err & 0xFFFFFF) | ((uint32_t)attempt << 24));
    if (err == ESP_OK) {
        set_sent(s);
        rx_start();
        return SEND_OK;
    }
    // A failed TX entry usually means the chip reset and lost its configuration.
    if (!cc1101_config_ok()) {
        radio_recover();
    } else {
        rx_start();
    }
    return SEND_RETRY;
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
        evlog_add(EV_REMOTE_IGNORED, 1, (uint32_t)b->frames);
    } else if (!hb_frame_parse(b->bits, dip, &code, NULL)) {
        // cannot happen: only parsed frames are stored
    } else {
        char mine[HBFAN_DIP_LEN + 1] = {0};
        if (hbfan_config_get_dip(mine) != ESP_OK || strcmp(dip, mine) != 0) {
            ESP_LOGI(TAG, "remote: DIP %s is another fan, ignored", dip);
            evlog_add(EV_REMOTE_IGNORED, 2, (uint32_t)b->frames);
        } else {
            hbfan_speed_t s = speed_from_code(code);
            ESP_LOGI(TAG, "remote: fan %s (%d frames), updating Home without re-sending", speed_name(s), b->frames);
            evlog_add(EV_REMOTE, (uint8_t)s, (uint32_t)b->frames);
            set_sent(s);  // the fan most likely followed its remote; no transmission
            if (s_report_cb) {
                s_report_cb(s);
            }
            used = true;
        }
    }
    b->frames = 0;
    return used;
}

// One settled app request being carried out: optional kick-start, then the target, with retries.
typedef struct {
    bool active;
    hbfan_speed_t target;
    bool kicked;            // high has been sent as a kick-start; target follows at kick_until_us
    int64_t kick_until_us;
    int attempts;           // failed sends of the current step
    int64_t next_us;        // earliest time for the next step or retry
} send_op_t;

static void op_begin(send_op_t *op, hbfan_speed_t target, int64_t now)
{
    if (op->active && op->kicked && (target == HBFAN_LOW || target == HBFAN_MED)) {
        // A new low/medium request during a kick-start keeps the kick running for its full time
        // and only changes what follows it.
        ESP_LOGI(TAG, "kick-start in progress: now ending at %s", speed_name(target));
        op->target = target;
        op->attempts = 0;
        return;
    }
    *op = (send_op_t){.active = true, .target = target, .next_us = now};
}

static void op_step(send_op_t *op, int64_t now)
{
    if (!op->active || now < op->next_us || (op->kicked && now < op->kick_until_us)) {
        return;
    }
    send_result_t r;
    bool done = false;
    if (!op->kicked && op->target == s_sent) {
        ESP_LOGI(TAG, "already %s, nothing to send", speed_name(op->target));
        evlog_add(EV_ALREADY, (uint8_t)op->target, 0);
        op->active = false;
        return;
    }
    if (!op->kicked && hbfan_needs_kick(s_sent, op->target)) {
        ESP_LOGI(TAG, "kick-start: high for %d ms before %s", KICK_MS, speed_name(op->target));
        evlog_add(EV_KICK, (uint8_t)op->target, 0);
        r = transmit(HBFAN_HIGH, op->attempts + 1);
        if (r == SEND_OK) {
            op->kicked = true;
            op->kick_until_us = esp_timer_get_time() + KICK_MS * 1000LL;
            op->attempts = 0;
            return;
        }
    } else {
        r = transmit(op->target, op->attempts + 1);
        done = (r == SEND_OK);
    }
    if (done) {
        op->active = false;
        return;
    }
    op->attempts++;
    if (r == SEND_GIVE_UP || op->attempts >= MAX_ATTEMPTS) {
        ESP_LOGE(TAG, "giving up on %s after %d attempt(s); Home reverts to %s", speed_name(op->target),
                 op->attempts, speed_name(s_sent));
        op->active = false;
        evlog_add(EV_GIVE_UP, (uint8_t)op->target, (uint32_t)s_sent);
        if (s_report_cb) {
            s_report_cb(s_sent);  // show what the fan is actually doing
        }
        return;
    }
    ESP_LOGW(TAG, "send failed, retry %d/%d in %d ms", op->attempts + 1, MAX_ATTEMPTS, RETRY_MS);
    op->next_us = esp_timer_get_time() + RETRY_MS * 1000LL;
}

static void rf_task(void *arg)
{
    (void)arg;
    burst_t burst = {0};
    bool have_request = false;
    hbfan_speed_t request = HBFAN_OFF;
    int64_t request_us = 0;
    send_op_t op = {0};
    int64_t next_health_us = esp_timer_get_time() + HEALTH_MS * 1000LL;
    uint32_t overflow_seen = 0;

    rx_start();
    for (;;) {
        hbfan_speed_t t;
        if (xQueueReceive(s_queue, &t, pdMS_TO_TICKS(POLL_MS)) == pdTRUE) {
            request = t;
            have_request = true;
            request_us = esp_timer_get_time();
        }

        drain_rx(&burst);
        int64_t now = esp_timer_get_time();
        s_last_loop_ms = (uint32_t)(now / 1000) | 1;  // never 0, which means "never ran"

        if (s_overflow != overflow_seen) {
            ESP_LOGW(TAG, "GDO2 pulse ring overflowed (%lu pulses dropped so far)", (unsigned long)s_overflow);
            evlog_add(EV_RX_OVERFLOW, 0, s_overflow);
            overflow_seen = s_overflow;
        }

        if (burst.frames > 0 && now - burst.last_us > REMOTE_QUIET_MS * 1000LL) {
            if (finish_burst(&burst) && (have_request || op.active)) {
                ESP_LOGI(TAG, "remote press overrides the pending app request");
                evlog_add(EV_REMOTE_OVERRIDE, 0, 0);
                have_request = false;
                op.active = false;
            }
        }

        if (have_request && now - request_us >= DEBOUNCE_MS * 1000LL) {
            have_request = false;
            if (s_settled_cb) {
                s_settled_cb(request);
            }
            op_begin(&op, request, now);
        }

        // While a newer request is still settling, hold the current operation (including the
        // end of a kick-start) so it can be retargeted instead of sending a stale speed. Also
        // hold it while a remote press is arriving: when the press finishes it cancels the
        // operation (the most recent action wins) instead of being sent over.
        if (!have_request && burst.frames == 0) {
            op_step(&op, esp_timer_get_time());
        }

        // Housekeeping only while nothing is in flight.
        now = esp_timer_get_time();
        bool idle = !have_request && !op.active && burst.frames == 0;
        if (idle && now >= next_health_us) {
            next_health_us = now + HEALTH_MS * 1000LL;
            if (!s_radio_ok || !cc1101_config_ok()) {
                if (s_radio_ok) {
                    evlog_add(EV_RADIO_CHECK_FAIL, 0, 0);
                }
                radio_recover();
            } else if (!s_rx_listening || now - s_rx_since_us >= RECAL_MS * 1000LL) {
                rx_start();  // retry a failed RX entry, or recalibrate for temperature drift
            }
        }
    }
}

esp_err_t fan_rf_start(hbfan_speed_t assumed_sent, fan_rf_settled_cb_t settled_cb, fan_rf_report_cb_t report_cb)
{
    s_sent = assumed_sent;
    s_saved = assumed_sent;
    s_settled_cb = settled_cb;
    s_report_cb = report_cb;
    s_queue = xQueueCreate(1, sizeof(hbfan_speed_t));
    if (s_queue == NULL) {
        ESP_LOGE(TAG, "no memory for the request queue; fan control disabled");
        return ESP_ERR_NO_MEM;
    }

    const cc1101_config_t radio = {
        .host = SPI2_HOST,
        .pin_sck = HB_PIN_SCK,
        .pin_mosi = HB_PIN_MOSI,
        .pin_miso = HB_PIN_MISO,
        .pin_cs = HB_PIN_CS,
        .freq_hz = HB_CARRIER_HZ,
    };
    ESP_LOGI(TAG, "board: %s (SCK %d, MOSI %d, MISO %d, CS %d, GDO0 %d, GDO2 %d)", HB_BOARD_NAME,
             HB_PIN_SCK, HB_PIN_MOSI, HB_PIN_MISO, HB_PIN_CS, HB_PIN_GDO0, HB_PIN_GDO2);
    esp_err_t err = cc1101_init(&radio);
    // ESP_ERR_NOT_FOUND: SPI is up but the chip did not answer (loose wire); the RF task keeps
    // trying to bring it back. Any other error means the SPI bus itself could not be set up.
    s_spi_ok = (err == ESP_OK || err == ESP_ERR_NOT_FOUND);
    if (err == ESP_OK) {
        err = hb_fan_tx_init(HB_PIN_GDO0);
        s_tx_inited = (err == ESP_OK);
    }
    s_radio_ok = (err == ESP_OK);
    if (s_radio_ok) {
        s_rx_ok = gdo2_init();
        ESP_LOGI(TAG, "CC1101 ready (VERSION 0x%02x), assuming fan is %s, remote receive %s", cc1101_version(),
                 speed_name(assumed_sent), s_rx_ok ? "on" : "OFF (GDO2 setup failed)");
    } else {
        ESP_LOGE(TAG, "CC1101 init failed: %s%s", esp_err_to_name(err), s_spi_ok ? " (will keep retrying)" : "");
    }
    if (xTaskCreate(rf_task, "fan_rf", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "could not start the RF task; fan control disabled");
        vQueueDelete(s_queue);
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return err;
}

uint32_t fan_rf_loop_age_s(void)
{
    uint32_t last = s_last_loop_ms;
    if (last == 0) {
        return 0xFFFF;  // task never ran
    }
    uint32_t age = ((uint32_t)(esp_timer_get_time() / 1000) - last) / 1000;
    return age > 0xFFFF ? 0xFFFF : age;
}

bool fan_rf_radio_ok(void) { return s_radio_ok; }

void fan_rf_request(hbfan_speed_t target)
{
    if (s_queue) {
        xQueueOverwrite(s_queue, &target);
    }
}
