// Minimal CC1101 driver for asynchronous OOK transmit (data on GDO0) with ESP-IDF.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int host;  // spi_host_device_t, e.g. SPI2_HOST
    int pin_sck;
    int pin_mosi;
    int pin_miso;
    int pin_cs;
    uint32_t freq_hz;  // carrier, e.g. 303900000
} cc1101_config_t;

// Initializes the SPI bus, resets the CC1101 and loads the async OOK configuration.
esp_err_t cc1101_init(const cc1101_config_t *cfg);

// Changes the carrier frequency (valid bands: 300-348, 387-464, 779-928 MHz; anything else
// returns ESP_ERR_INVALID_ARG). The fixed TEST0/FSCAL2 values are tuned for the 300-348 MHz band.
esp_err_t cc1101_set_frequency(uint32_t freq_hz);

// True if the chip answers (CHIP_RDYn low) and its configuration and carrier still match what
// cc1101_init() loaded. False after a chip reset (registers back to power-on defaults).
bool cc1101_config_ok(void);

// Resets the chip and reloads the configuration and the last carrier. Leaves it in IDLE.
esp_err_t cc1101_restore(void);

// Recursive lock around the radio. Every SPI access takes it; hold it across a multi-step
// sequence (e.g. a whole transmission) to keep other tasks off the radio meanwhile.
void cc1101_lock(void);
void cc1101_unlock(void);

// Enters TX; the radio then keys the carrier from the level on GDO0.
esp_err_t cc1101_tx_begin(void);

// Returns to IDLE.
esp_err_t cc1101_tx_end(void);

// Enters RX; demodulated data appears on GDO2 (IOCFG2 = 0x0D, async serial data out).
// Leave with cc1101_tx_end() (IDLE) or cc1101_tx_begin().
esp_err_t cc1101_rx_begin(void);

// Received signal strength in dBm (approximate; the offset is band-dependent). Valid in RX.
int cc1101_rssi_dbm(void);

uint8_t cc1101_partnum(void);   // expect 0x00
uint8_t cc1101_version(void);   // expect 0x14 (some clones 0x04)
uint8_t cc1101_marcstate(void); // 0x01 IDLE, 0x13 TX

// Reads a configuration register (0x00-0x2E). For diagnostics.
uint8_t cc1101_read_reg(uint8_t addr);

// Writes a configuration register. For diagnostics (e.g. forcing a GDO pin level).
esp_err_t cc1101_write_reg(uint8_t addr, uint8_t val);

#ifdef __cplusplus
}
#endif
