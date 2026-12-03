// ESP32-H2 to CC1101 wiring, shared by the RF test app and the Matter app.
// These are the soldered perfboard pins (2026-11-23): CS 22, MISO 1, GDO0 12.
// The Fan Bridge v1.0 board (hw/) was laid out for the earlier breadboard pins
// (MISO 0, CS 1, GDO0 10; FW_PINS in hw/scripts/design.py), so it needs its own pin set before it is flashed.
// Avoid GPIO 2, 3, 8, 9, 25 (strapping, LED, BOOT), 23/24 (console UART), 26/27 (USB).
#pragma once

#define HB_PIN_SCK 4
#define HB_PIN_MOSI 5   // CC1101 SI
#define HB_PIN_MISO 1   // CC1101 SO
#define HB_PIN_CS 22    // CC1101 CSN
#define HB_PIN_GDO0 12  // RMT output -> CC1101 GDO0 (TX data)
#define HB_PIN_GDO2 11  // CC1101 GDO2 (async RX data) -> GPIO input

#define HB_CARRIER_HZ 303900000UL
