#include "test_mode.h"

#include <stdio.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "esp_console.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hb_board_pins.h"
#include "hb_fan_frame.h"
#include "hb_fan_tx.h"
#ifndef HB_PIN_LED_R
#include "led_strip.h"
#endif

#define PIN_BUTTON 9  // BOOT button, active low. Do not hold during reset (download mode).
#define PIN_LED 8     // DevKit addressable RGB LED (boards without HB_PIN_LED_*)

#define TEST_REPEATS 10
#define LONG_PRESS_MS 1000
#define POLL_MS 10
#define DEBOUNCE_MS 30
#define LED_LEVEL 24  // 0-255; the LED is very bright at full scale

static const char *TAG = "test_mode";

typedef struct {
    uint8_t r, g, b;
} rgb_t;

static const rgb_t k_living = {0, 0, LED_LEVEL};
static const rgb_t k_greenhouse = {0, LED_LEVEL, 0};
static const rgb_t k_bedroom = {LED_LEVEL / 2, 0, LED_LEVEL};
static const rgb_t k_white = {LED_LEVEL, LED_LEVEL, LED_LEVEL};
static const rgb_t k_red = {LED_LEVEL, 0, 0};
static const rgb_t k_off = {0, 0, 0};

typedef struct {
    const char *name;
    const char *dip;     // DIP card value
    int code;            // speed code 0-3
    const char *bits;    // captured frame to replay as-is, or NULL to build from dip/code
    const rgb_t *color;
} step_t;

static const step_t k_steps[] = {
    {"Living off (captured)", "0001", 3, "0111100011111101111101", &k_living},
    {"Living low", "0001", 0, NULL, &k_living},
    {"Living medium", "0001", 1, NULL, &k_living},
    {"Living high (captured)", "0001", 2, "0111100011111101011100", &k_living},
    {"Greenhouse off (predicted)", "1001", 3, NULL, &k_greenhouse},
    {"Greenhouse high (predicted)", "1001", 2, NULL, &k_greenhouse},
    {"Bedroom off (captured)", "1100", 3, "0111001111111101110010", &k_bedroom},
};
#define NUM_STEPS ((int)(sizeof(k_steps) / sizeof(k_steps[0])))

static volatile int s_step;  // 0-based

#ifdef HB_PIN_LED_R
// Discrete red, green and blue LEDs: each is just on or off.
static void led(const rgb_t *c)
{
    gpio_set_level(HB_PIN_LED_R, c->r > 0);
    gpio_set_level(HB_PIN_LED_G, c->g > 0);
    gpio_set_level(HB_PIN_LED_B, c->b > 0);
}

static void led_init(void)
{
    const gpio_config_t leds = {
        .pin_bit_mask = 1ULL << HB_PIN_LED_R | 1ULL << HB_PIN_LED_G | 1ULL << HB_PIN_LED_B,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&leds));
    led(&k_off);
}
#else
static led_strip_handle_t s_led;

static void led(const rgb_t *c)
{
    if (s_led == NULL) {
        return;
    }
    led_strip_set_pixel(s_led, 0, c->r, c->g, c->b);
    led_strip_refresh(s_led);
}

static void led_init(void)
{
    led_strip_config_t strip_cfg = {
        .strip_gpio_num = PIN_LED,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    led_strip_rmt_config_t rmt_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 16 * 1000 * 1000,  // divides the H2's 32 MHz RMT clock exactly
    };
    esp_err_t err = led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &s_led);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RGB LED unavailable (%s); button still works", esp_err_to_name(err));
        s_led = NULL;
    }
}
#endif

static void blink(const rgb_t *c, int n, int on_ms, int off_ms)
{
    for (int i = 0; i < n; i++) {
        led(c);
        vTaskDelay(pdMS_TO_TICKS(on_ms));
        led(&k_off);
        vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
}

static void show_step(void)
{
    const step_t *s = &k_steps[s_step];
    led(&k_off);
    vTaskDelay(pdMS_TO_TICKS(300));
    blink(s->color, s_step + 1, 250, 250);
    led(s->color);  // steady fan color = ready
    ESP_LOGI(TAG, "step %d/%d: %s", s_step + 1, NUM_STEPS, s->name);
}

static void send_step(void)
{
    const step_t *s = &k_steps[s_step];
    char bits[HB_FRAME_BITS + 1];
    if (s->bits != NULL) {
        snprintf(bits, sizeof(bits), "%s", s->bits);
    } else if (!hb_frame_build(s->dip, (hb_speed_code_t)s->code, bits)) {
        ESP_LOGE(TAG, "step %d: bad table entry", s_step + 1);
        return;
    }

    led(&k_white);
    esp_err_t err = hb_fan_tx_send_bits(bits, TEST_REPEATS);
    ESP_LOGI(TAG, "SEND step %d \"%s\" dip=%s code=%d%d %s x%d -> %s", s_step + 1, s->name, s->dip,
             (s->code >> 1) & 1, s->code & 1, bits, TEST_REPEATS, esp_err_to_name(err));
    if (err == ESP_OK) {
        led(s->color);
    } else {
        blink(&k_red, 3, 150, 150);
        led(s->color);
    }
}

static void button_task(void *arg)
{
    show_step();

    bool down = false;
    bool long_fired = false;
    int held_ms = 0;
    int stable_ms = 0;
    int last_raw = 1;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        int raw = gpio_get_level(PIN_BUTTON);
        if (raw != last_raw) {
            last_raw = raw;
            stable_ms = 0;
            continue;
        }
        if (stable_ms < DEBOUNCE_MS) {
            stable_ms += POLL_MS;
            continue;
        }

        bool pressed = raw == 0;
        if (pressed && !down) {
            down = true;
            long_fired = false;
            held_ms = 0;
        } else if (pressed && down) {
            held_ms += POLL_MS;
            if (!long_fired && held_ms >= LONG_PRESS_MS) {
                long_fired = true;
                s_step = (s_step + 1) % NUM_STEPS;
                show_step();
            }
        } else if (!pressed && down) {
            down = false;
            if (!long_fired) {
                send_step();
            }
        }
    }
}

void test_mode_start(bool radio_ok)
{
    led_init();

    const gpio_config_t btn = {
        .pin_bit_mask = 1ULL << PIN_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&btn));

    if (!radio_ok) {
        blink(&k_red, 5, 150, 150);  // radio missing: sends will fail until wiring is fixed
    }
    xTaskCreate(button_task, "test_btn", 4096, NULL, 5, NULL);
}

static int cmd_step(int argc, char **argv)
{
    if (argc >= 2) {
        int n = atoi(argv[1]);
        if (n < 1 || n > NUM_STEPS) {
            printf("step must be 1-%d\n", NUM_STEPS);
            return 1;
        }
        s_step = n - 1;
        show_step();
    }
    for (int i = 0; i < NUM_STEPS; i++) {
        printf("%c %d  %s\n", i == s_step ? '>' : ' ', i + 1, k_steps[i].name);
    }
    return 0;
}

void test_mode_register_cmd(void)
{
    const esp_console_cmd_t cmd = {
        .command = "step",
        .help = "step [n]: list button test steps, or jump to step n",
        .func = cmd_step,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}
