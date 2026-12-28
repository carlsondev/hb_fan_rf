// Harbor Breeze RF test console for ESP32-H2 + CC1101.
//
// Commands (type `help` in the serial monitor):
//   info                      CC1101 part/version/state
//   raw  <22 bits> [repeats]  send a captured frame as-is
//   fan  <dip> <code> [rep]   build and send, e.g. `fan 0001 10` (Living Room, high)
//   freq <MHz>                retune, e.g. `freq 303.875`
//   selftest                  check the frame builder against the Flipper captures
//   step [n]                  list the BOOT-button test steps, or jump to step n
//
// BOOT button test mode (see test_mode.h): short press sends the current step, hold 1 s for next.
//
// Speed codes: 11 = off, 10 = high, 01 = medium, 00 = low.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cc1101.h"
#include "driver/spi_master.h"
#include "hb_board_pins.h"
#include "esp_console.h"
#include "esp_log.h"
#include "hb_fan_frame.h"
#include "hb_fan_tx.h"
#include "rx_test.h"
#include "test_mode.h"

// Wiring: components/hb_rf/include/hb_board_pins.h. GDO2 is used by the `rx` command (rx_test.c).

#define DEFAULT_REPEATS 10

static const char *TAG = "main";

static int parse_repeats(int argc, char **argv, int idx)
{
    if (argc > idx) {
        int r = atoi(argv[idx]);
        if (r >= 1 && r <= 100) {
            return r;
        }
    }
    return DEFAULT_REPEATS;
}

static int cmd_info(int argc, char **argv)
{
    printf("PARTNUM=0x%02x VERSION=0x%02x MARCSTATE=0x%02x\n", cc1101_partnum(), cc1101_version(),
           cc1101_marcstate());
    return 0;
}

static int cmd_regs(int argc, char **argv)
{
    // Config registers 0x00-0x2E. After init, expect e.g. IOCFG0(0x02)=2e PKTCTRL0(0x08)=32
    // FREQ2..0(0x0d-0x0f)=0b b0 3f. Power-on defaults instead (3f / 45 / 1e c4 ec) mean the chip reset.
    for (int a = 0; a <= 0x2E; a++) {
        printf("%02x:%02x%s", a, cc1101_read_reg((uint8_t)a), (a % 8 == 7) ? "\n" : "  ");
    }
    printf("\nMARCSTATE=0x%02x\n", cc1101_marcstate());
    return 0;
}

static int cmd_raw(int argc, char **argv)
{
    if (argc < 2 || !hb_frame_is_valid_bits(argv[1])) {
        printf("usage: raw <22 bits of 0/1> [repeats]\n");
        return 1;
    }
    esp_err_t err = hb_fan_tx_send_bits(argv[1], parse_repeats(argc, argv, 2));
    printf("%s\n", esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
}

static int cmd_fan(int argc, char **argv)
{
    if (argc < 3 || strlen(argv[2]) != 2 || (argv[2][0] != '0' && argv[2][0] != '1') ||
        (argv[2][1] != '0' && argv[2][1] != '1')) {
        printf("usage: fan <dip, e.g. 0001> <code: 11|10|01|00> [repeats]\n");
        return 1;
    }
    int code = (int)strtol(argv[2], NULL, 2);
    esp_err_t err = hb_fan_tx_send(argv[1], (hb_speed_code_t)code, parse_repeats(argc, argv, 3));
    printf("%s\n", esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
}

static int cmd_freq(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: freq <MHz>\n");
        return 1;
    }
    double mhz = atof(argv[1]);
    if (mhz < 300.0 || mhz > 348.0) {
        printf("keep it in the 300-348 MHz band\n");
        return 1;
    }
    esp_err_t err = cc1101_set_frequency((uint32_t)(mhz * 1e6 + 0.5));
    printf("%s\n", esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
}

static int cmd_selftest(int argc, char **argv)
{
    static const struct {
        const char *dip;
        int code;
        const char *captured;
    } v[] = {
        {"0001", 3, "0111100011111101111101"}, {"0001", 0, "0111100011111100011010"},
        {"0001", 1, "0111100011111100111011"}, {"0001", 2, "0111100011111101011100"},
        {"1100", 3, "0111001111111101110010"}, {"1100", 0, "0111001111111100011111"},
        {"1100", 1, "0111001111111100110000"}, {"1100", 2, "0111001111111101010001"},
    };
    int fails = 0;
    char out[HB_FRAME_BITS + 1];
    for (size_t i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
        hb_frame_build(v[i].dip, (hb_speed_code_t)v[i].code, out);
        int ok = strcmp(out, v[i].captured) == 0;
        printf("%s %d%d %s %s\n", v[i].dip, (v[i].code >> 1) & 1, v[i].code & 1, out, ok ? "PASS" : "FAIL");
        fails += !ok;
    }
    return fails ? 1 : 0;
}

static void register_cmd(const char *name, const char *help, esp_console_cmd_func_t fn)
{
    const esp_console_cmd_t cmd = {
        .command = name,
        .help = help,
        .func = fn,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}

void app_main(void)
{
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
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "CC1101 init failed: %s", esp_err_to_name(err));
    } else {
        ESP_ERROR_CHECK(hb_fan_tx_init(HB_PIN_GDO0));
    }
    test_mode_start(err == ESP_OK);

    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.prompt = "fan>";
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG  // Fan Bridge v1.0: the USB-C port is the H2's own USB
    esp_console_dev_usb_serial_jtag_config_t usb_cfg = ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&usb_cfg, &repl_cfg, &repl));
#else
    esp_console_dev_uart_config_t uart_cfg = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_uart(&uart_cfg, &repl_cfg, &repl));
#endif

    esp_console_register_help_command();
    register_cmd("info", "CC1101 part/version/state", cmd_info);
    register_cmd("regs", "dump CC1101 config registers", cmd_regs);
    register_cmd("raw", "raw <22 bits> [repeats]: send a frame as-is", cmd_raw);
    register_cmd("fan", "fan <dip> <code> [repeats]: 11 off, 10 high, 01 med, 00 low", cmd_fan);
    register_cmd("freq", "freq <MHz>: retune the carrier", cmd_freq);
    register_cmd("selftest", "check frame builder against captures", cmd_selftest);
    test_mode_register_cmd();
    rx_test_register_cmd();

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}
