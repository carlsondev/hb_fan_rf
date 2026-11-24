// `rx [seconds]`: puts the CC1101 in receive mode and listens on GDO2 (GPIO 11).
// Prints edges per second (receiver noise), RSSI, and every decoded remote frame. Experiment for
// the receive phase: does the radio hear the remote, from how far, and how noisy is GDO2?
#include "rx_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cc1101.h"
#include "driver/gpio.h"
#include "esp_console.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"
#include "hb_board_pins.h"
#include "hb_fan_frame.h"
#include "hb_fan_rx_decode.h"
#include "soc/gpio_struct.h"

#define PIN_GDO2 HB_PIN_GDO2
#define RING_LEN 4096

typedef struct {
    uint32_t dur_us;
    uint8_t level;  // level that lasted dur_us
} pulse_t;

static pulse_t s_ring[RING_LEN];
static volatile uint32_t s_head;  // written by the ISR
static volatile uint32_t s_tail;  // written by the task
static volatile uint32_t s_overflow;
static volatile uint32_t s_edges;
static int64_t s_last_us;
static int s_last_level;
static bool s_isr_ready;

static void IRAM_ATTR gdo2_isr(void *arg)
{
    (void)arg;
    int64_t now = esp_timer_get_time();
    int level = gpio_ll_get_level(&GPIO, PIN_GDO2);  // gpio_get_level() is not in IRAM
    if (level == s_last_level) {
        return;  // missed the opposite edge; the next real change will carry the time
    }
    int64_t d = now - s_last_us;
    uint32_t next = (s_head + 1) % RING_LEN;
    if (next == s_tail) {
        s_overflow++;
    } else {
        s_ring[s_head].dur_us = d > 0xFFFFFFFF ? 0xFFFFFFFF : (uint32_t)d;
        s_ring[s_head].level = (uint8_t)s_last_level;
        s_head = next;
    }
    s_last_us = now;
    s_last_level = level;
    s_edges++;
}

static const char *speed_name(hb_speed_code_t s)
{
    switch (s) {
    case HB_SPEED_OFF: return "off";
    case HB_SPEED_LOW: return "low";
    case HB_SPEED_MED: return "medium";
    default: return "high";
    }
}

static int cmd_rx(int argc, char **argv)
{
    int seconds = argc > 1 ? atoi(argv[1]) : 10;
    if (seconds < 1 || seconds > 600) {
        printf("usage: rx [seconds 1-600]\n");
        return 1;
    }

    if (!s_isr_ready) {
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << PIN_GDO2,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_ANYEDGE,
        };
        ESP_ERROR_CHECK(gpio_config(&io));
        // IRAM: keep timestamping edges while flash is busy (NVS writes).
        esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {  // INVALID_STATE: already installed
            printf("gpio isr service: %s\n", esp_err_to_name(err));
            return 1;
        }
        ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_GDO2, gdo2_isr, NULL));
        gpio_intr_disable(PIN_GDO2);
        s_isr_ready = true;
    }

    esp_err_t err = cc1101_rx_begin();
    if (err != ESP_OK) {
        printf("could not enter RX: %s\n", esp_err_to_name(err));
        return 1;
    }

    s_head = s_tail = 0;
    s_overflow = 0;
    s_edges = 0;
    s_last_us = esp_timer_get_time();
    s_last_level = gpio_get_level(PIN_GDO2);
    gpio_intr_enable(PIN_GDO2);

    hb_rx_decoder_t dec;
    hb_rx_decoder_reset(&dec);
    // Pulse-length histograms in 50 us buckets up to 1500 us (last bucket = longer).
    enum { BUCKETS = 31 };
    uint32_t hist_hi[BUCKETS] = {0}, hist_lo[BUCKETS] = {0};
    int shown_invalid = 0;
    char run_bits[HB_FRAME_BITS + 1] = {0};
    int run_count = 0;
    int run_rssi = 0;
    int64_t run_last_us = 0;
    int invalid = 0, valid = 0;

    printf("listening %d s on GDO2 (GPIO %d). Press the remote.\n", seconds, PIN_GDO2);
    int64_t start = esp_timer_get_time();
    int64_t next_report = start + 1000000;
    uint32_t edges_at_report = 0;

    while (esp_timer_get_time() - start < (int64_t)seconds * 1000000) {
        while (s_tail != s_head) {
            pulse_t p = s_ring[s_tail];
            s_tail = (s_tail + 1) % RING_LEN;
            int b = p.dur_us / 50 < BUCKETS - 1 ? p.dur_us / 50 : BUCKETS - 1;
            if (p.level) {
                hist_hi[b]++;
            } else if (p.dur_us < 4000) {
                hist_lo[b]++;
            }
            if (!hb_rx_decoder_feed(&dec, p.level, p.dur_us)) {
                continue;
            }
            char dip[5];
            hb_speed_code_t speed;
            bool light_on;
            if (!hb_frame_parse(dec.bits, dip, &speed, &light_on)) {
                invalid++;
                if (shown_invalid < 3) {
                    printf("  rejected %s\n", dec.bits);
                    shown_invalid++;
                }
                continue;
            }
            valid++;
            int64_t now = esp_timer_get_time();
            if (run_count > 0 && strcmp(run_bits, dec.bits) == 0 && now - run_last_us < 200000) {
                run_count++;
            } else {
                if (run_count > 0) {
                    printf("  ... %d repeats\n", run_count);
                }
                memcpy(run_bits, dec.bits, sizeof(run_bits));
                run_count = 1;
                run_rssi = cc1101_rssi_dbm();
                printf("FRAME %s  dip %s  fan %s  light %s  b8-13 %.6s  rssi %d dBm\n", dec.bits, dip,
                       speed_name(speed), light_on ? "on" : "off", dec.bits + 8, run_rssi);
            }
            run_last_us = now;
        }

        int64_t now = esp_timer_get_time();
        if (run_count > 0 && now - run_last_us > 300000) {
            printf("  ... %d repeats\n", run_count);
            run_count = 0;
        }
        if (now >= next_report) {
            uint32_t e = s_edges;
            printf("[%2d s] %5lu edges/s  rssi %d dBm  overflow %lu\n", (int)((now - start) / 1000000),
                   (unsigned long)(e - edges_at_report), cc1101_rssi_dbm(), (unsigned long)s_overflow);
            edges_at_report = e;
            next_report += 1000000;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    gpio_intr_disable(PIN_GDO2);
    cc1101_tx_end();  // back to IDLE
    if (run_count > 0) {
        printf("  ... %d repeats\n", run_count);
    }
    printf("pulse lengths (us)    high   low\n");
    for (int i = 0; i < BUCKETS; i++) {
        if (hist_hi[i] || hist_lo[i]) {
            printf("  %4d-%-4d        %6lu %6lu\n", i * 50, i == BUCKETS - 1 ? 9999 : i * 50 + 49,
                   (unsigned long)hist_hi[i], (unsigned long)hist_lo[i]);
        }
    }
    printf("done: %lu edges, %d valid frames, %d invalid candidates, %lu ring overflows\n",
           (unsigned long)s_edges, valid, invalid, (unsigned long)s_overflow);
    return 0;
}

// `gdo2`: checks the GDO2 -> GPIO 11 wire by making the CC1101 drive GDO2 low, then high
// (IOCFG2 0x2F = constant 0, 0x6F = constant 0 inverted), reading GPIO 11 each time.
static int cmd_gdo2(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (s_isr_ready) {
        gpio_isr_handler_remove(PIN_GDO2);
        s_isr_ready = false;  // rx re-configures the pin and interrupt next time
    }
    gpio_reset_pin(PIN_GDO2);
    gpio_set_direction(PIN_GDO2, GPIO_MODE_INPUT);
    uint8_t saved = cc1101_read_reg(0x00);
    const struct { uint8_t cfg; const char *what; int expect; } t[] = {
        {0x2F, "forced low ", 0}, {0x6F, "forced high", 1}, {0x2F, "forced low ", 0}, {0x6F, "forced high", 1},
    };
    int ok = 1;
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        cc1101_write_reg(0x00, t[i].cfg);
        vTaskDelay(pdMS_TO_TICKS(5));
        int lvl = gpio_get_level(PIN_GDO2);
        printf("GDO2 %s: GPIO %d reads %d %s\n", t[i].what, PIN_GDO2, lvl, lvl == t[i].expect ? "ok" : "WRONG");
        ok &= lvl == t[i].expect;
    }
    cc1101_write_reg(0x00, saved);
    printf("IOCFG2 restored to 0x%02x. Wire %s\n", cc1101_read_reg(0x00), ok ? "OK" : "NOT CONNECTED or on another pin");
    return ok ? 0 : 1;
}

// `probe`: wiring check that needs no working SPI. Uses what a powered CC1101 does by itself
// after power-up (IOCFG0 default 0x3F: GDO0 = 26 MHz / 192 clock; IOCFG2 default 0x29:
// GDO2 = CHIP_RDYn, low when ready) and how SO behaves with CSN high (high impedance) and low
// (driven low once ready). Takes over GPIO 0/1/10/11 from the drivers; reboot afterwards.
// Only meaningful right after a power-up/reset if SPI never worked (a successful init changes
// IOCFG0/IOCFG2).
static int count_edges(int pin, int ms)
{
    int edges = 0, last = gpio_get_level(pin);
    int64_t end = esp_timer_get_time() + ms * 1000;
    while (esp_timer_get_time() < end) {
        int l = gpio_get_level(pin);
        edges += l != last;
        last = l;
    }
    return edges;
}

static int cmd_probe(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const int GDO0 = HB_PIN_GDO0, SO = HB_PIN_MISO, CSN = HB_PIN_CS;
    if (s_isr_ready) {
        gpio_isr_handler_remove(PIN_GDO2);
        s_isr_ready = false;
    }
    gpio_reset_pin(GDO0);
    gpio_set_direction(GDO0, GPIO_MODE_INPUT);
    gpio_reset_pin(PIN_GDO2);
    gpio_set_direction(PIN_GDO2, GPIO_MODE_INPUT);
    gpio_reset_pin(SO);
    gpio_set_direction(SO, GPIO_MODE_INPUT);
    gpio_set_pull_mode(SO, GPIO_PULLUP_ONLY);
    gpio_reset_pin(CSN);
    gpio_set_direction(CSN, GPIO_MODE_OUTPUT);

    int e = count_edges(GDO0, 20);
    printf("GDO0 (GPIO %d): %d edges in 20 ms  -> %s\n", GDO0, e,
           e > 1000 ? "clock present: chip alive, GDO0 wire OK" : e > 0 ? "some activity (unexpected)" : "no clock");
    int g2 = gpio_get_level(PIN_GDO2);
    printf("GDO2 (GPIO %d): %d  -> %s\n", PIN_GDO2, g2, g2 == 0 ? "low = chip ready, GDO2 wire OK" : "high (not ready or not connected)");

    gpio_set_level(CSN, 1);
    vTaskDelay(pdMS_TO_TICKS(2));
    int so_hi = gpio_get_level(SO);
    gpio_set_level(CSN, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    int so_lo = gpio_get_level(SO);
    gpio_set_level(CSN, 1);
    printf("SO (GPIO %d) with CSN (GPIO %d) high: %d (expect 1), low: %d (expect 0)  -> %s\n", SO, CSN, so_hi, so_lo,
           (so_hi == 1 && so_lo == 0) ? "CSN and SO wires OK" :
           (so_hi == 1 && so_lo == 1) ? "SO never pulled low: CSN or SO wire not connected" :
           (so_hi == 0 && so_lo == 0) ? "SO stuck low: SO shorted to GND or on another pin" : "odd result");
    printf("If GDO0, GDO2, CSN and SO all pass but SPI reads 0x00, check SCK (GPIO %d) and SI (GPIO %d).\n"
           "Reboot (press RESET) before using other commands.\n", HB_PIN_SCK, HB_PIN_MOSI);
    return 0;
}

// `pinscan`: for every free GPIO, count edges for 20 ms (looks for the GDO0 power-up clock)
// and read the level with pull-up and with pull-down (a driven pin reads the same both ways).
// Leaves out strapping/LED/BOOT (2, 3, 8, 9, 25), console UART (23, 24) and USB (26, 27).
// Takes the pins away from the drivers; reboot afterwards.
static int cmd_pinscan(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    static const int pins[] = {0, 1, 4, 5, 10, 11, 12, 13, 14, 22};
    if (s_isr_ready) {
        gpio_isr_handler_remove(PIN_GDO2);
        s_isr_ready = false;
    }
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        int p = pins[i];
        gpio_reset_pin(p);
        gpio_set_direction(p, GPIO_MODE_INPUT);
        gpio_set_pull_mode(p, GPIO_FLOATING);
        vTaskDelay(pdMS_TO_TICKS(2));
        int e = count_edges(p, 20);
        gpio_set_pull_mode(p, GPIO_PULLUP_ONLY);
        vTaskDelay(pdMS_TO_TICKS(2));
        int up = gpio_get_level(p);
        gpio_set_pull_mode(p, GPIO_PULLDOWN_ONLY);
        vTaskDelay(pdMS_TO_TICKS(2));
        int down = gpio_get_level(p);
        gpio_set_pull_mode(p, GPIO_FLOATING);
        printf("GPIO %2d: %5d edges/20ms, pull-up %d, pull-down %d  -> %s\n", p, e, up, down,
               e > 1000 ? "clock" : up == down ? (up ? "driven high" : "driven low") : "floating");
    }
    printf("Reboot (press RESET) before using other commands.\n");
    return 0;
}

void rx_test_register_cmd(void)
{
    const esp_console_cmd_t probe_cmd = {
        .command = "probe",
        .help = "wiring check without SPI (run right after a reset)",
        .func = cmd_probe,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&probe_cmd));

    const esp_console_cmd_t pinscan_cmd = {
        .command = "pinscan",
        .help = "edges and pull-up/pull-down levels on every free GPIO (run right after a reset)",
        .func = cmd_pinscan,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&pinscan_cmd));

    const esp_console_cmd_t gdo2_cmd = {
        .command = "gdo2",
        .help = "check the GDO2 -> GPIO 11 wire",
        .func = cmd_gdo2,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&gdo2_cmd));

    const esp_console_cmd_t cmd = {
        .command = "rx",
        .help = "rx [seconds]: listen for the remote on GDO2 (GPIO 11), print frames and noise",
        .func = cmd_rx,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}
