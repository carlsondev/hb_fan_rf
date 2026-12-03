# Perfboard unit

The bridge in use today: an ESP32-H2-DevKitM-1 (4 MB) plugged into two 15-pin socket strips on a perfboard, with an Elecrow CC1101 module (WRF11010R) mounted coil side up between the strips, under the DevKit. The module's pin row goes through a slot in the perfboard and eight insulated wires on the underside run from the module pins to the socket tails. The module's spring antenna sticks out past the DevKit's chip-antenna end. Soldered and brought up on 2026-11-23.

![Wiring](wiring_perfboard.png)

The diagram shows the module beside the DevKit for clarity; the connections are what matter. Slot detail: [perfboard_slot.png](perfboard_slot.png).

## Pin map

These are the values in `components/hb_rf/include/hb_board_pins.h`.

| CC1101 pin | Signal | DevKit pin | Header row |
|---|---|---|---|
| +3.3V | power | 3V3 | 3V3/G/1/4/5 row |
| GND | ground | G | 3V3/G/1/4/5 row |
| SI | MOSI | GPIO 5 | 3V3/G/1/4/5 row |
| SCK | SPI clock | GPIO 4 | 3V3/G/1/4/5 row |
| SO | MISO | GPIO 1 | 3V3/G/1/4/5 row |
| GDO2 | RX data | GPIO 11 | 11/12/22 row |
| GDO0 | TX data (RMT) | GPIO 12 | 11/12/22 row |
| CSN | chip select | GPIO 22 | 11/12/22 row |

The module's printed pin order is +3.3V, SI, SCK, SO, GDO2, GND, GDO0, CSN. Wire by the printed labels.

The earlier breadboard setup used SO 0, CSN 1 and GDO0 10. The perfboard moved those three to shorten and untangle the underside runs. None of the pins in use is an H2 strapping pin (2, 3, 8, 9, 25), the RGB LED (8), BOOT (9), UART0 (23, 24) or USB (26, 27).

## Notes

- The module is tuned for 433 MHz, so it is down some dB at 304 MHz. It reaches the Living Room and Bedroom fans; the Greenhouse fan needed the board close by.
- Insulate every wire. A bare GDO0 socket bridging to its neighbour on the breadboard made the CC1101 stop answering SPI.
- Use the DevKit's UART USB-C port for the console and flashing.
- If `info` reads 0x00 or 0xFF, run `probe` and `pinscan` in the RF test app right after a reset ([rf_test_app.md](rf_test_app.md)). On first power-up of this unit, `pinscan` showed all six signal pins held low with no GDO0 clock: the +3.3V wire had come off.
- Bring-up results: `info` 0x00/0x14, `gdo2` OK, `selftest` 8/8, `rx 60` decoded all 8 Living Room remote presses (381 frames, 0 invalid, RSSI -70 to -81 dBm), and `fan 0001 10 20` turned the Living Room fan to high.
