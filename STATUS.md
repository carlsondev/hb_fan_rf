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
- `cc1101.c`: `IOCFG0 = 0x2E` (GDO0 high impedance) instead of 0x0D. Transmit verified on the Living Room fan.
- Speed labels renamed to the confirmed map (`HB_SPEED_LOW/MED/HIGH/OFF` = 0/1/2/3; values and frames unchanged) in the header, console help, README, test-mode steps and host test.

Done on real fans (303.9 MHz, details below): all three fans (Living Room 0001, Bedroom 1100, Greenhouse 1001) respond to all four speed codes (11 off, 10 high, 01 medium, 00 low). The Greenhouse frames were predicted by the checksum formula, so the formula is confirmed on a third address. The Greenhouse only responds with the board very close to it. The Living Room fan starts from off at any speed (no need to go through high).

Not yet done (next, in order):
1. Step 3 of the project: present the esp-matter plan before writing it.

Matter firmware requirements noted so far:
- Kick-start: from off, a request for medium or low sends high first, waits a few seconds, then sends the target. (Fans start more reliably at high. The Living Room fan did start directly on low in testing, so this is insurance.) Whether low also gets the kick, and the kick length, to settle in the plan.

## RF test results (2026-11-21)

The real remote cycles Off -> High -> Medium -> Low -> Off (not Off -> Low -> Med -> High as the handoff assumed).

| Fan state before | Sent | Carrier / repeats | Result |
|---|---|---|---|
| Living off | `raw 0111100011111101111101` (captured low) | 303.9 MHz / 10 | No response |
| Living off | `raw 0111100011111101011100` (captured high) | 303.9 MHz / 10 | Fan started on high. First confirmed CC1101 control. |
| Living high | `fan 0001 00` | 303.9 MHz / 10 | Not sent: CC1101 stopped answering SPI (all reads 0xFF) about 20 s after the high send ended, with nothing touched. |
| Living off | `raw 0111100011111101011100` (captured high), after insulated rewire, `IOCFG0 = 0x2E` | 303.9 MHz / 10 | Fan started on high. TX works with GDO0 high impedance. |
| Living high | `fan 0001 00` | 303.9 MHz / 10 | Slowed down, did not turn off. Looked like low, maybe medium (hard to tell by eye). |
| Living running (code 00) | `fan 0001 11` | 303.9 MHz / 10 | Fan turned off. Code `11` is OFF, not low as the handoff assumed. Explains the earlier "no response" from off. |
| Living off | `fan 0001 01` | 303.9 MHz / 10 | Fan started; looked like medium or high. |
| Living on code 01 | `fan 0001 00` | 303.9 MHz / 10 | No visible change. 00 vs 01 (low vs medium) still unresolved by eye. |
| Living after remote OFF -> HIGH | (remote press) | | Fan sped up, so 01/00 are both below high. |
| Living on remote MED | `fan 0001 00 20` | 303.9 MHz / 20 | Fan slowed down. Code `00` is LOW. |
| Living low | `fan 0001 01 20` | 303.9 MHz / 20 | Fan sped up to medium. Code `01` is MEDIUM. |
| Living off | `fan 0001 00 20` (renamed firmware) | 303.9 MHz / 20 | Fan started on low. It does not need to start at high. |
| Greenhouse off | `fan 1001 10` (predicted high) x3 | 303.9 MHz / 20, 20, 50 | No response (first send was before the wall switches were on). |
| Greenhouse off | `fan <dip> 10 20` for all 14 DIPs except 0001 and 1100 | 303.9 MHz / 20 each | No response at any code (possibly a slight movement, unconfirmed). |
| Bedroom low-medium | `fan 1100 11 20` | 303.9 MHz / 20 | Fan stopped. Off works on the Bedroom fan. |
| Bedroom off | `fan 1100 10 20` | 303.9 MHz / 20 | Fan started on high. |
| Bedroom high | `fan 1100 01 20` | 303.9 MHz / 20 | Slowed to medium. |
| Bedroom medium | `fan 1100 00 20` | 303.9 MHz / 20 | Slowed to low. Bedroom fully mapped, same codes as Living Room. |
| Greenhouse off, board as close to the fan as possible | `fan 1001 10 30` (predicted high) | 303.9 MHz / 30 | Fan started on high. DIP 1001 is correct and the checksum formula holds for a third address. Earlier failures were range. |
| Greenhouse high | `fan 1001 01 30` (predicted) | 303.9 MHz / 30 | Slowed to medium. |
| Greenhouse medium | `fan 1001 00 30` (predicted) | 303.9 MHz / 30 | Slowed to low. |
| Greenhouse low | `fan 1001 11 30` (predicted) | 303.9 MHz / 30 | Fan turned off. Greenhouse fully mapped. |

Greenhouse: resolved as a range problem. From close range the predicted frame works, so DIP 1001 and the checksum formula are confirmed. Range from one central board to the Greenhouse is the open question for the Matter design (antenna, PA setting, or a separate unit near that fan).

Speed codes, confirmed on the Living Room fan: `11` off, `10` high, `01` medium, `00` low. Each remote press counts the code down (11 -> 10 -> 01 -> 00 -> 11). The firmware, README and test-mode labels still say "11 = low" and need renaming (labels only, no frame changes).

CC1101 dropout: reads stayed 0xFF through a reseat, an RTS reset and a USB power cycle. After disconnecting GDO0 (pin 10) and GDO2 (pin 11) and power-cycling, `info` read `0x00/0x14`, IDLE again. Leading suspect (unproven): `IOCFG0 = 0x0D` lets the CC1101 drive GDO0 while the RMT holds the same pin low (handoff section 6 caveat). Fix GDO0 before reconnecting it.

Follow-up: flashed `IOCFG0 = 0x2E` (CC1101 never drives GDO0; `regs` confirms 02:2e, selftest 8/8). Reconnecting only the GDO0 wire made `info` read 0xFF again before any send, so the drive-conflict theory doesn't explain it. New suspect: the bare GDO0 socket bridging to a neighboring pin on the 2.0 mm header.

Confirmed electrical: unplugging the GDO0 wire with the board still powered (no reset) brought `info` straight back to `0x00/0x14`, IDLE. The fault is at the GDO0 socket, not module damage or firmware. Insulate or solder GDO0 before reconnecting. TX with `IOCFG0 = 0x2E` is not yet verified.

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
