// ESP32-H2 to CC1101 wiring, shared by the RF test app and the Matter app.
// The same pins are used on the DevKitM-1 perfboard and the Fan Bridge v1.0 board (hw/, design.check() asserts it).
// Matches STATUS.md "Wiring" and docs/wiring_perfboard.svg. If you change a pin, update both.
// Avoid GPIO 2, 3, 8, 9, 25 (strapping, LED, BOOT), 23/24 (console UART), 26/27 (USB).
#pragma once

#define HB_PIN_SCK 4
#define HB_PIN_MOSI 5   // CC1101 SI
#define HB_PIN_MISO 0   // CC1101 SO
#define HB_PIN_CS 1     // CC1101 CSN
#define HB_PIN_GDO0 10  // RMT output -> CC1101 GDO0 (TX data)
#define HB_PIN_GDO2 11  // CC1101 GDO2 (async RX data) -> GPIO input

#define HB_CARRIER_HZ 303900000UL
