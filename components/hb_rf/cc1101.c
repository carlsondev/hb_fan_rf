#include "cc1101.h"

#include <stdio.h>
#include <string.h>

#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "cc1101";

// Configuration registers
#define REG_IOCFG2 0x00
#define REG_IOCFG0 0x02
#define REG_FIFOTHR 0x03
#define REG_PKTCTRL0 0x08
#define REG_FSCTRL1 0x0B
#define REG_FREQ2 0x0D
#define REG_FREQ1 0x0E
#define REG_FREQ0 0x0F
#define REG_MDMCFG4 0x10
#define REG_MDMCFG3 0x11
#define REG_MDMCFG2 0x12
#define REG_MDMCFG1 0x13
#define REG_MDMCFG0 0x14
#define REG_MCSM0 0x18
#define REG_FOCCFG 0x19
#define REG_AGCCTRL2 0x1B
#define REG_AGCCTRL1 0x1C
#define REG_AGCCTRL0 0x1D
#define REG_FREND1 0x21
#define REG_FREND0 0x22
#define REG_FSCAL3 0x23
#define REG_FSCAL2 0x24
#define REG_FSCAL1 0x25
#define REG_FSCAL0 0x26
#define REG_TEST2 0x2C
#define REG_TEST1 0x2D
#define REG_TEST0 0x2E
#define REG_PATABLE 0x3E

// Status registers (read with burst bit set)
#define STS_PARTNUM 0x30
#define STS_VERSION 0x31
#define STS_RSSI 0x34
#define STS_MARCSTATE 0x35

// Command strobes
#define CMD_SRES 0x30
#define CMD_SCAL 0x33
#define CMD_SRX 0x34
#define CMD_STX 0x35
#define CMD_SIDLE 0x36
#define CMD_SFRX 0x3A
#define CMD_SFTX 0x3B

#define HDR_READ 0x80
#define HDR_BURST 0x40

#define MARC_IDLE 0x01
#define MARC_RX 0x0D
#define MARC_TX 0x13

#define XTAL_HZ 26000000ULL

static spi_device_handle_t s_dev;

static esp_err_t xfer(const uint8_t *tx, uint8_t *rx, size_t len)
{
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };
    return spi_device_polling_transmit(s_dev, &t);
}

static esp_err_t strobe(uint8_t cmd)
{
    uint8_t tx = cmd, rx = 0;
    return xfer(&tx, &rx, 1);
}

static esp_err_t write_reg(uint8_t addr, uint8_t val)
{
    uint8_t tx[2] = {addr, val};
    uint8_t rx[2];
    return xfer(tx, rx, 2);
}

static esp_err_t write_burst(uint8_t addr, const uint8_t *data, size_t n)
{
    uint8_t tx[9] = {0};
    uint8_t rx[9];
    if (n > 8) {
        return ESP_ERR_INVALID_SIZE;
    }
    tx[0] = addr | HDR_BURST;
    memcpy(&tx[1], data, n);
    return xfer(tx, rx, n + 1);
}

static uint8_t read_status(uint8_t addr)
{
    uint8_t tx[2] = {addr | HDR_READ | HDR_BURST, 0};
    uint8_t rx[2] = {0};
    if (xfer(tx, rx, 2) != ESP_OK) {
        return 0xFF;
    }
    return rx[1];
}

uint8_t cc1101_partnum(void) { return read_status(STS_PARTNUM); }
uint8_t cc1101_version(void) { return read_status(STS_VERSION); }
uint8_t cc1101_marcstate(void) { return read_status(STS_MARCSTATE) & 0x1F; }

esp_err_t cc1101_write_reg(uint8_t addr, uint8_t val)
{
    return write_reg(addr, val);
}

uint8_t cc1101_read_reg(uint8_t addr)
{
    uint8_t tx[2] = {(uint8_t)(addr | HDR_READ), 0};
    uint8_t rx[2] = {0};
    if (xfer(tx, rx, 2) != ESP_OK) {
        return 0xFF;
    }
    return rx[1];
}

static esp_err_t wait_state(uint8_t want, int timeout_ms)
{
    // Record each distinct MARCSTATE seen, to diagnose failed transitions.
    uint8_t trace[16];
    int n = 0;
    for (int i = 0; i < timeout_ms * 10; i++) {
        uint8_t st = cc1101_marcstate();
        if (n == 0 || (trace[n - 1] != st && n < (int)sizeof(trace))) {
            trace[n++] = st;
        }
        if (st == want) {
            return ESP_OK;
        }
        esp_rom_delay_us(100);
    }
    char buf[sizeof(trace) * 5 + 1];
    int len = 0;
    for (int i = 0; i < n; i++) {
        len += snprintf(buf + len, sizeof(buf) - len, " 0x%02x", trace[i]);
    }
    ESP_LOGW(TAG, "wanted MARCSTATE 0x%02x, saw:%s", want, buf);
    return ESP_ERR_TIMEOUT;
}

esp_err_t cc1101_set_frequency(uint32_t freq_hz)
{
    uint32_t word = (uint32_t)((((uint64_t)freq_hz << 16) + XTAL_HZ / 2) / XTAL_HZ);
    ESP_RETURN_ON_ERROR(strobe(CMD_SIDLE), TAG, "idle");
    ESP_RETURN_ON_ERROR(write_reg(REG_FREQ2, (word >> 16) & 0xFF), TAG, "freq2");
    ESP_RETURN_ON_ERROR(write_reg(REG_FREQ1, (word >> 8) & 0xFF), TAG, "freq1");
    ESP_RETURN_ON_ERROR(write_reg(REG_FREQ0, word & 0xFF), TAG, "freq0");
    ESP_RETURN_ON_ERROR(strobe(CMD_SCAL), TAG, "cal");
    vTaskDelay(pdMS_TO_TICKS(2));
    ESP_LOGI(TAG, "carrier %lu Hz (FREQ word 0x%06lx)", (unsigned long)freq_hz, (unsigned long)word);
    return ESP_OK;
}

esp_err_t cc1101_init(const cc1101_config_t *cfg)
{
    spi_bus_config_t bus = {
        .sclk_io_num = cfg->pin_sck,
        .mosi_io_num = cfg->pin_mosi,
        .miso_io_num = cfg->pin_miso,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 16,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(cfg->host, &bus, SPI_DMA_DISABLED), TAG, "bus");

    spi_device_interface_config_t dev = {
        .clock_speed_hz = 4 * 1000 * 1000,  // CC1101 allows up to 6.5 MHz for burst access
        .mode = 0,
        .spics_io_num = cfg->pin_cs,
        .queue_size = 1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(cfg->host, &dev, &s_dev), TAG, "device");

    ESP_RETURN_ON_ERROR(strobe(CMD_SRES), TAG, "reset");
    vTaskDelay(pdMS_TO_TICKS(5));

    uint8_t part = cc1101_partnum();
    uint8_t ver = cc1101_version();
    ESP_LOGI(TAG, "PARTNUM=0x%02x VERSION=0x%02x", part, ver);
    if (ver == 0x00 || ver == 0xFF) {
        ESP_LOGE(TAG, "no CC1101 response; check wiring and 3.3 V power");
        return ESP_ERR_NOT_FOUND;
    }

    // Async serial OOK, modeled on the Flipper Zero "OOK 650 async" preset.
    static const uint8_t regs[][2] = {
        {REG_IOCFG2, 0x0D},   // GDO2: async serial data out (for receiving later)
        {REG_IOCFG0, 0x2E},   // GDO0: high impedance, so only the RMT drives it (TX data input).
                              // 0x0D let the CC1101 drive GDO0 against the RMT. Kept as the safer
                              // setting; the 2026-11-21 SPI dropout was a shorted GDO0 socket.
        {REG_FIFOTHR, 0x47},
        {REG_PKTCTRL0, 0x32}, // async serial mode, infinite length, no CRC
        {REG_FSCTRL1, 0x06},
        {REG_MDMCFG4, 0x17},  // ~650 kHz RX bandwidth
        {REG_MDMCFG3, 0x32},
        {REG_MDMCFG2, 0x30},  // ASK/OOK, no preamble/sync
        {REG_MDMCFG1, 0x00},
        {REG_MDMCFG0, 0x00},
        {REG_MCSM0, 0x18},    // auto-calibrate when leaving IDLE
        {REG_FOCCFG, 0x18},
        {REG_AGCCTRL2, 0x07},
        {REG_AGCCTRL1, 0x00},
        {REG_AGCCTRL0, 0x91},
        {REG_FREND1, 0xB6},
        {REG_FREND0, 0x11},   // OOK: PATABLE[0] for '0', PATABLE[1] for '1'
        {REG_FSCAL3, 0xE9},
        {REG_FSCAL2, 0x2A},
        {REG_FSCAL1, 0x00},
        {REG_FSCAL0, 0x1F},
        {REG_TEST2, 0x81},
        {REG_TEST1, 0x35},
        {REG_TEST0, 0x0B},    // low-band VCO setting (below ~323 MHz)
    };
    for (size_t i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        ESP_RETURN_ON_ERROR(write_reg(regs[i][0], regs[i][1]), TAG, "reg 0x%02x", regs[i][0]);
    }

    // Carrier off for '0', about +10 dBm for '1'.
    static const uint8_t patable[2] = {0x00, 0xC0};
    ESP_RETURN_ON_ERROR(write_burst(REG_PATABLE, patable, sizeof(patable)), TAG, "patable");

    return cc1101_set_frequency(cfg->freq_hz);
}

esp_err_t cc1101_tx_begin(void)
{
    ESP_RETURN_ON_ERROR(strobe(CMD_SIDLE), TAG, "idle");
    ESP_RETURN_ON_ERROR(strobe(CMD_SFTX), TAG, "flush");
    ESP_RETURN_ON_ERROR(strobe(CMD_STX), TAG, "tx");
    esp_err_t err = wait_state(MARC_TX, 5);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "did not reach TX, MARCSTATE=0x%02x", cc1101_marcstate());
    }
    return err;
}

esp_err_t cc1101_rx_begin(void)
{
    ESP_RETURN_ON_ERROR(strobe(CMD_SIDLE), TAG, "idle");
    ESP_RETURN_ON_ERROR(strobe(CMD_SFRX), TAG, "flush");
    ESP_RETURN_ON_ERROR(strobe(CMD_SRX), TAG, "rx");
    esp_err_t err = wait_state(MARC_RX, 5);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "did not reach RX, MARCSTATE=0x%02x", cc1101_marcstate());
    }
    return err;
}

int cc1101_rssi_dbm(void)
{
    // Datasheet section 17.3: two's complement in 0.5 dB steps, minus an offset (~74 dB).
    int raw = read_status(STS_RSSI);
    int v = raw >= 128 ? raw - 256 : raw;
    return v / 2 - 74;
}

esp_err_t cc1101_tx_end(void)
{
    ESP_RETURN_ON_ERROR(strobe(CMD_SIDLE), TAG, "idle");
    return wait_state(MARC_IDLE, 5);
}
