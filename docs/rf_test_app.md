# RF test app (`hb_fan_rf`)

The top-level ESP-IDF project (`main/` plus `components/hb_rf/`). It sends and receives remote frames from a serial console and has a button test mode that needs no laptop. Use it for wiring checks and RF experiments; the Matter app in `matter/` is what runs day to day.

## Build and flash

ESP-IDF v6.0.2, target `esp32h2`. The `espressif/led_strip` component downloads on the first build.

```
. ~/esp/esp-idf/export.sh
idf.py set-target esp32h2
idf.py build
idf.py -p /dev/cu.usbserial-XXXX flash monitor
```

On the DevKitM-1, use the USB-C port labeled UART. Opening the serial port resets the board, so wait about 2 s before typing.

Flashing this app over the Matter app overwrites the Matter app's NVS (this app starts at 0x10000, where the Matter partition table puts `nvs`). Going back to the Matter app then needs an erase, a re-pair in Home and the DIP set again; see [matter_app.md](matter_app.md).

## Console commands

| Command | What it does |
|---|---|
| `info` | CC1101 part number, version and state. Expect `PARTNUM=0x00 VERSION=0x14`. 0x00/0x00 or 0xFF means wiring. |
| `regs` | Dump the CC1101 config registers. |
| `selftest` | Build the 8 captured frames and compare. All 8 lines should say PASS. |
| `raw <22 bits> [repeats]` | Send a frame as-is. |
| `fan <dip> <code> [repeats]` | Build and send a frame, e.g. `fan 0001 10 20`. Codes: `11` off, `10` high, `01` medium, `00` low. |
| `freq <MHz>` | Retune the carrier (default 303.9). |
| `rx [seconds]` | Listen on GDO2 and print decoded frames, RSSI and noise counts. |
| `gdo2` | Force GDO2 low and high through IOCFG2 and check that GPIO 11 follows. |
| `probe` | Wiring check without SPI: GDO0 clock (about 5,000 edges per 20 ms at power-up), GDO2 level, SO following CSN. Run right after a reset. |
| `pinscan` | Edge count and pull-up/pull-down level on every free GPIO. Finds a missing or misrouted wire without SPI. Run right after a reset. |
| `step [n]` | List the button test steps, or jump to step n. |

## Bring-up sequence

1. `probe` right after a reset, then `info`, `gdo2` and `selftest`.
2. `rx 60` and press the fan's remote a few times. Each press should decode as 40 to 50 identical frames for that remote's DIP.
3. From near the fan: `fan 0001 10 20` (Living Room high), then `fan 0001 11 20` (off).
4. If nothing responds, try `freq 303.875` or `freq 304.25` and repeat. The Greenhouse fan needs the board close to it and about 30 repeats.

## Button test mode

Uses the DevKit's BOOT button (GPIO 9) and RGB LED (WS2812 on GPIO 8). Power the board from any USB supply on the UART port.

- Short press: send the current step (LED white while sending).
- Hold 1 s: next step. The LED blinks the step number in the fan's color, then stays on.
- Colors: Living Room blue, Greenhouse green, Bedroom purple. Red blinks after a press mean the send failed.
- 5 red blinks at power-up: the CC1101 was not detected.
- Do not hold BOOT while plugging in or pressing RESET; that enters download mode.

| Step | Frame |
|---|---|
| 1 | Living Room off |
| 2 | Living Room low |
| 3 | Living Room medium |
| 4 | Living Room high |
| 5 | Greenhouse off |
| 6 | Greenhouse high |
| 7 | Bedroom off |

Each step sends 10 repeats at the current carrier. On Fan Bridge v1.0 the same colors show on the discrete red, green and blue LEDs, each fully on or off (purple is red + blue, white is all three).
