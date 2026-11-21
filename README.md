# hb_fan_rf

ESP32-H2 + CC1101 test app that replays and builds Harbor Breeze (Rhine 7098T) fan remote frames at 303.9 MHz. This is the RF layer only. Matter comes next.

## Wiring

| CC1101 pin | ESP32-H2 GPIO |
|---|---|
| VCC | 3V3 (not 5V) |
| GND | GND |
| SCK | 4 |
| MOSI (SI) | 5 |
| MISO (SO) | 0 |
| CSN | 1 |
| GDO0 | 10 |
| GDO2 | 11 (unused for now, for receive later) |

These pins are set as defines at the top of `main/main.c`. Change them if your header labels differ. Avoid GPIO 2, 3, 8, 9, 25, 23/24 and 26/27.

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
   `raw 0111100011111101111101` (Living Room, low)
4. Find out which of the two "medium" codes is off:
   `fan 0001 00`, then `fan 0001 01`
5. Try the predicted Greenhouse frames (this checks the checksum formula):
   `fan 1001 11` (low), `fan 1001 10` (high)
6. If nothing responds, try `freq 303.875` or `freq 304.25`, then repeat steps 3 to 5.

Speed codes: `11` low, `10` high, `00`/`01` medium and off.

## Button test mode (no laptop needed)

Power the board from any USB supply on the UART port, then use the onboard BOOT button and RGB LED.

- Short press: send the current step (LED white while sending).
- Hold 1 s: next step. The LED blinks the step number in the fan's color, then stays on.
- Colors: Living blue, Greenhouse green, Bedroom purple. Red blinks after a press mean the send failed (CC1101 not responding).
- 5 red blinks at power-up: the CC1101 was not detected.
- Do not hold BOOT while plugging in or pressing RESET; that enters download mode.

| Step | Frame | Notes |
|---|---|---|
| 1 | Living low | captured |
| 2 | Living code `00` | off or medium? |
| 3 | Living code `01` | off or medium? |
| 4 | Living high | captured |
| 5 | Greenhouse low | predicted (checksum test) |
| 6 | Greenhouse high | predicted (checksum test) |
| 7 | Bedroom low | captured |

Each step sends 10 repeats at the current carrier (303.9 MHz by default). The console `step [n]` lists the steps or jumps to one, and every send is logged on the serial port.
