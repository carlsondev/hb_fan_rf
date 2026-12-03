# hb_fan_rf

ESP32-H2 + CC1101 test app that replays and builds Harbor Breeze (Rhine 7098T) fan remote frames at 303.9 MHz. This is the RF layer only. Matter comes next.

## Wiring

| CC1101 pin | ESP32-H2 GPIO |
|---|---|
| VCC | 3V3 (not 5V) |
| GND | GND |
| SCK | 4 |
| MOSI (SI) | 5 |
| MISO (SO) | 1 |
| CSN | 22 |
| GDO0 | 12 |
| GDO2 | 11 (receive: `rx` command, and the Matter app follows the remote) |

These pins are set in `components/hb_rf/include/hb_board_pins.h`, shared by this app and the Matter app. Change them there if your header labels differ, and keep `docs/wiring_perfboard.svg` in step. Avoid GPIO 2, 3, 8, 9, 25, 23/24 and 26/27.

Antenna: the modules are tuned for 433 MHz. If range is poor, solder a 24.7 cm straight wire (quarter wave at 304 MHz) to the ANT pad.

## Build

Requires ESP-IDF v5.3 or newer.

```
idf.py set-target esp32h2
idf.py build flash monitor
```

## Test sequence

1. `info`: expect `PARTNUM=0x00 VERSION=0x14` (some clones report 0x04). 0x00 or 0xFF means a wiring problem.
2. `selftest`: all 8 lines should say PASS.
3. Replay a captured frame from right under the Living Room fan, with the fan off:
   `raw 0111100011111101011100` (Living Room, high)
4. Step through the speeds: `fan 0001 01` (medium), `fan 0001 00` (low), `fan 0001 11` (off).
5. Try the predicted Greenhouse frames (this checks the checksum formula), fan off first:
   `fan 1001 10` (high), then `fan 1001 11` (off)
6. If nothing responds, try `freq 303.875` or `freq 304.25`, then repeat steps 3 to 5.

Speed codes (confirmed on the Living Room fan): `11` off, `10` high, `01` medium, `00` low. Each remote press counts down: off, high, medium, low, off.

## Button test mode (no laptop needed)

Power the board from any USB supply on the UART port, then use the onboard BOOT button and RGB LED.

- Short press: send the current step (LED white while sending).
- Hold 1 s: next step. The LED blinks the step number in the fan's color, then stays on.
- Colors: Living blue, Greenhouse green, Bedroom purple. Red blinks after a press mean the send failed (CC1101 not responding).
- 5 red blinks at power-up: the CC1101 was not detected.
- Do not hold BOOT while plugging in or pressing RESET; that enters download mode.

| Step | Frame | Notes |
|---|---|---|
| 1 | Living off | captured |
| 2 | Living low (`00`) | built |
| 3 | Living medium (`01`) | built |
| 4 | Living high | captured |
| 5 | Greenhouse off | predicted (checksum test) |
| 6 | Greenhouse high | predicted (checksum test) |
| 7 | Bedroom off | captured |

Each step sends 10 repeats at the current carrier (303.9 MHz by default). The console `step [n]` lists the steps or jumps to one, and every send is logged on the serial port.
