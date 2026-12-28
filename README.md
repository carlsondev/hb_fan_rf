# hb_fan_rf

Firmware and hardware for controlling old Harbor Breeze RF ceiling fans (Rhine 7098T remote, 303.9 MHz OOK) from Apple Home over Matter. Each fan gets its own bridge: an ESP32-H2 running esp-matter as a Thread router, plus a CC1101 that transmits the remote's frames and listens for the real remote so Home stays in sync.

## Status

- Protocol decoded and confirmed on all three fans (Living Room 0001, Bedroom 1100, Greenhouse 1001). See [docs/protocol.md](docs/protocol.md).
- Matter app (`matter/`) controls the Living Room fan from Apple Home and follows presses of the physical remote.
- Hardware in use: one soldered perfboard unit (ESP32-H2-DevKitM-1 with an Elecrow CC1101 module underneath). See [docs/perfboard.md](docs/perfboard.md).
- Fan Bridge v1.0, a factory-assembled board, is designed and waiting on parts before the JLCPCB assembly order. See [hw/README.md](hw/README.md). Build the firmware for it with the Fan Bridge board selected (see Pins below).

## Repository layout

| Path | What |
|---|---|
| `components/hb_rf/` | Shared RF layer: CC1101 driver, frame builder/parser, RMT transmitter, receive decoder, board pins (`include/hb_board_pins.h`). |
| `main/` | RF test app (`hb_fan_rf`): serial console for sending, receiving and checking wiring, plus a button test mode. |
| `matter/` | Matter app (`hb_fan_matter`): one Matter Fan endpoint per board, over Thread. |
| `test/` | Host tests (plain gcc) for the frame builder, receive decoder and fan speed logic. |
| `flipper_sub_files/` | The original Flipper Zero captures of the remote. |
| `tools/serial_logger.py` | Logs the board's serial output with wall-clock time; can dump the on-device event log. |
| `hw/` | Fan Bridge v1.0: generator scripts, KiCad 7 project, JLCPCB files. |
| `docs/` | Documentation, wiring diagrams, renders. Dated lab notes are in `docs/notes/`. |

## Documentation

- [docs/protocol.md](docs/protocol.md): frame format, timing, checksum, speed codes.
- [docs/rf_test_app.md](docs/rf_test_app.md): building the RF test app, console commands, test sequence, button test mode.
- [docs/matter_app.md](docs/matter_app.md): building, pairing, per-board setup, how the app behaves, event log.
- [docs/perfboard.md](docs/perfboard.md): the perfboard unit, pin map and wiring.
- [hw/README.md](hw/README.md): Fan Bridge v1.0 board files and design notes.
- [docs/custom_board_feasibility.md](docs/custom_board_feasibility.md): why the custom board is ESP32-H2 + CC1101.
- [docs/notes/STATUS.md](docs/notes/STATUS.md): dated bring-up and test log, plus Mac setup. Not kept up to date.
- [docs/notes/harbor-breeze-matter-handoff.md](docs/notes/harbor-breeze-matter-handoff.md): original handoff notes (hardware on hand, FCC filing, first decode). Some of it was later corrected; the docs above win.

## Toolchain

- ESP-IDF v6.0.2, target `esp32h2`.
- esp-matter `release/v1.6.1` for the Matter app.
- Mac setup steps are in [docs/notes/STATUS.md](docs/notes/STATUS.md#setting-up-a-new-mac).

Quick start for the Matter app (details in [docs/matter_app.md](docs/matter_app.md)):

```
. ~/esp/esp-idf/export.sh
. ~/esp/esp-matter/export.sh
cd matter
idf.py set-target esp32h2
idf.py build
idf.py -p /dev/cu.usbserial-XXXX erase-flash flash monitor
```

Host tests:

```
cd test
gcc -Wall -Wextra -Werror -I../components/hb_rf/include ../components/hb_rf/hb_fan_frame.c test_frame.c -o test_frame && ./test_frame
gcc -Wall -Wextra -Werror -I../components/hb_rf/include ../components/hb_rf/hb_fan_frame.c ../components/hb_rf/hb_fan_rx_decode.c test_rx_decode.c -o test_rx_decode && ./test_rx_decode ../flipper_sub_files
gcc -Wall -Wextra -Werror -I../matter/main ../matter/main/fan_logic.c test_fan_logic.c -o test_fan_logic && ./test_fan_logic
```

## Pins

Both apps take their pins from `components/hb_rf/include/hb_board_pins.h`, which picks a pin set by board (menuconfig: "HB fan bridge board" > "Board"). The default is the perfboard.

| CC1101 | Perfboard | Fan Bridge v1.0 |
|---|---|---|
| SCK | 4 | 4 |
| SI (MOSI) | 5 | 5 |
| SO (MISO) | 1 | 0 |
| CSN | 22 | 1 |
| GDO0 (TX data, RMT) | 12 | 10 |
| GDO2 (RX data) | 11 | 11 |

Fan Bridge v1.0 also has discrete LEDs on GPIO 12 (red), 13 (green) and 22 (blue), so a perfboard build drives its LEDs instead of the CC1101. Never flash a perfboard build to it. To build for Fan Bridge v1.0, either pick it in `idf.py menuconfig`, or start from a fresh `sdkconfig` and add the board fragment:

```
# RF test app (repo root)
rm -f sdkconfig && idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.board.fan_bridge_v1" build
# Matter app (matter/)
rm -f sdkconfig && idf.py -D IDF_TARGET=esp32h2 -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.board.fan_bridge_v1" build
```

Both apps log the board and pins at boot (`board: Fan Bridge v1.0 (SCK 4, ...)`), so check that line after flashing. On Fan Bridge v1.0 the console is on the USB-C port (USB Serial/JTAG, `/dev/cu.usbmodem*` on a Mac) and the RF test app's test mode drives the discrete LEDs.
