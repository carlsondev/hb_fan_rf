// ESP32-H2 to CC1101 wiring, shared by the RF test app and the Matter app.
// The board is picked in menuconfig ("HB fan bridge board" > "Board", CONFIG_HB_BOARD_*),
// or with the sdkconfig.board.fan_bridge_v1 fragment (see README "Pins").
// Avoid GPIO 2, 3, 8, 9, 25 (strapping, DevKit LED, BOOT), 23/24 (console UART), 26/27 (USB).
#pragma once

#include "sdkconfig.h"

#if defined(CONFIG_HB_BOARD_FAN_BRIDGE_V1)
// Fan Bridge v1.0 (hw/). Must match FW_PINS in hw/scripts/design.py, which design.check()
// asserts against the board netlist.
#define HB_BOARD_NAME "Fan Bridge v1.0"
#define HB_PIN_SCK 4
#define HB_PIN_MOSI 5   // CC1101 SI
#define HB_PIN_MISO 0   // CC1101 SO
#define HB_PIN_CS 1     // CC1101 CSN
#define HB_PIN_GDO0 10  // RMT output -> CC1101 GDO0 (TX data)
#define HB_PIN_GDO2 11  // CC1101 GDO2 (async RX data) -> GPIO input
// Discrete LEDs, active high. No WS2812 on GPIO 8 (it is only a strap pull-up here).
#define HB_PIN_LED_R 12
#define HB_PIN_LED_G 13
#define HB_PIN_LED_B 22
#elif defined(CONFIG_HB_BOARD_PERFBOARD)
// Soldered perfboard (2026-11-23), docs/perfboard.md.
#define HB_BOARD_NAME "perfboard"
#define HB_PIN_SCK 4
#define HB_PIN_MOSI 5   // CC1101 SI
#define HB_PIN_MISO 1   // CC1101 SO
#define HB_PIN_CS 22    // CC1101 CSN
#define HB_PIN_GDO0 12  // RMT output -> CC1101 GDO0 (TX data)
#define HB_PIN_GDO2 11  // CC1101 GDO2 (async RX data) -> GPIO input
#else
#error "No board selected: set CONFIG_HB_BOARD_* in menuconfig (HB fan bridge board > Board)"
#endif

#define HB_CARRIER_HZ 303900000UL
