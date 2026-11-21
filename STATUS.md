# Status and laptop setup

Read `harbor-breeze-matter-handoff.md` first for the protocol, the hardware and the open questions. This file covers what has been done since and how to set up a new machine.

## Where things stand (2026-11-21)

Done:
- ESP-IDF v6.0.2 installed (the version esp-matter recommends; it covers the "v5.4 or newer" requirement). The app builds with no errors or warnings. No compile fixes were needed.
- Host test `test/test_frame.c`: 8/8 PASS. All eight Flipper `.sub` files decode to the frames in the handoff.
- Flashed to one ESP32-H2-DevKitM-1 (v1.2 board, sample chip rev v0.1). On-device `selftest`: 8/8 PASS.
- CC1101 wired (pinout below) and detected: `PARTNUM=0x00 VERSION=0x14`, carrier 303.9 MHz (FREQ word 0x0bb03f).
- Transmit path verified 8/8 with sends to unused DIP `0000` (`fan 0000 11 3`, returns `ESP_OK`). One earlier attempt failed with "did not reach TX, MARCSTATE=0x00"; that failure didn't happen again, and the radio's registers were intact afterwards. The firmware now logs the MARCSTATE trace if it recurs.
- BOOT-button test mode built, flashed and checked on the board (see README "Button test mode").

Small changes made to the original zip (no protocol changes):
- `hb_fan_tx.c`: returns `ESP_ERR_INVALID_STATE` instead of crashing if the radio failed to init.
- `sdkconfig.defaults`: 4 MB flash.
- `main/test_mode.c/.h`: button test mode, `step` console command. Uses `espressif/led_strip` 3.1.1 (RMT at 16 MHz, an exact divisor of the H2's 32 MHz clock).
- `cc1101.c` / `main.c`: `cc1101_read_reg()`, `regs` console command, MARCSTATE trace on TX timeout.

Not yet done (next, in order):
1. Living Room replay: fan off, then button step 1 or `raw 0111100011111101111101`.
2. Codes `00` / `01` on Living Room (steps 2 and 3) to find which is off.
3. Greenhouse predicted frames (steps 5 and 6) to test the checksum.
4. If no response: `freq 304.25` or `freq 303.875`, and/or more repeats.
5. Then step 3 of the project: present the esp-matter plan before writing it.

## Wiring (DevKitM-1 silkscreen labels)

The board's left pin row is labeled J2 and the right row J4 (Espressif's guide calls them J1 and J3).

| CC1101 pin | Board pin | Side |
|---|---|---|
| +3.3V | 3V3 | left |
| GND | G | left |
| CSN | 1 | left |
| SO | 0 | left |
| SCK | 4 | left |
| SI | 5 | left |
| GDO0 | 10 | right |
| GDO2 | 11 | right (wired; for receive later) |

The CC1101 module's header is 2.0 mm pitch. It's connected with DuPont jumpers that have their plastic housings removed. If `info` ever reads 0x00 or 0xFF, reseat those sockets first.

Use the USB-C port labeled **UART** (console and flashing), not the one labeled USB.

## Setting up a new Mac

1. Prerequisites:
   ```
   brew install cmake ninja dfu-util python@3.12 ccache
   ```
2. ESP-IDF v6.0.2:
   ```
   mkdir -p ~/esp && cd ~/esp
   git clone -b v6.0.2 --depth 1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git
   cd esp-idf
   PATH="/opt/homebrew/opt/python@3.12/libexec/bin:$PATH" ./install.sh esp32h2
   ```
3. In each new shell:
   ```
   export PATH="/opt/homebrew/opt/python@3.12/libexec/bin:$PATH"
   . ~/esp/esp-idf/export.sh
   ```
4. Build and flash (the `espressif/led_strip` component downloads on the first build):
   ```
   idf.py set-target esp32h2
   idf.py build
   ls /dev/cu.usbserial-*          # the UART port name differs per machine
   idf.py -p /dev/cu.usbserial-XXXX flash monitor
   ```
   The board is already flashed with the current firmware, so flashing is only needed after code changes.

Opening the serial port resets the board, so wait about 2 seconds after connecting before typing commands.
