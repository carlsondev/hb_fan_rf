// ESP32-H2-DevKitM-1 to CC1101 wiring, shared by the RF test app and the Matter app.
// Perfboard build (2026-11-23): CS 22, MISO 1, GDO0 12. STATUS.md "Wiring" and
// docs/wiring_perfboard.svg still show the breadboard mapping (CS 1, MISO 0, GDO0 10).
// Avoid GPIO 2, 3, 8, 9, 25 (strapping, LED, BOOT), 23/24 (console UART), 26/27 (USB).
#pragma once

#define HB_PIN_SCK 4
#define HB_PIN_MOSI 5   // CC1101 SI
#define HB_PIN_MISO 1   // CC1101 SO
#define HB_PIN_CS 22    // CC1101 CSN
#define HB_PIN_GDO0 12  // RMT output -> CC1101 GDO0 (TX data)
#define HB_PIN_GDO2 11  // CC1101 GDO2 (async RX data) -> GPIO input

#define HB_CARRIER_HZ 303900000UL
