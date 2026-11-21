# Harbor Breeze RF Fans to Matter: Handoff Notes

Context for continuing the project in Claude Code. It covers everything learned so far that is not already in `hb_fan_rf.zip`: hardware on hand, the remote's FCC filing, the decoded protocol, open questions, caveats in the untested firmware, and the plan for the Matter phase.

---

## Handoff prompt

Paste this into the new session along with this file, `hb_fan_rf.zip`, and the eight Flipper `.sub` captures.

```
I'm making three old Harbor Breeze RF ceiling fans controllable over Matter using ESP32-H2 boards and CC1101 radios. Read harbor-breeze-matter-handoff.md first; it has the decoded RF protocol, the hardware I own, and open questions. hb_fan_rf.zip is an ESP-IDF test app written in an earlier session without a compiler, so expect build errors.

Step 1: Install ESP-IDF (v5.4 or newer) for the esp32h2 target, unzip the project, and get it to build. Run the host test in test/ first. Fix compile errors without changing the protocol logic (frame layout, timings, checksum).

Step 2: Help me flash one ESP32-H2-DevKitM-1 wired to a CC1101 and run the test sequence in the README: info, selftest, raw replay of a captured frame, then the 00/01 speed codes to find which one is off, then the predicted Greenhouse frames to check the checksum.

Step 3 (after RF works): present a plan for the Matter firmware with esp-matter (Thread, Fan device type, possibly one bridge for all three fans) before writing it.

Present a plan before any large change. My personal GitHub account is "Carlson Dev" if we push this anywhere.
```

---

## 1. Goal

- Make three Harbor Breeze ceiling fans (old 303.9 MHz RF remotes) show up as Matter fans, without buying smart fans.
- Approach: an ESP32-H2 running esp-matter over Thread, plus a CC1101 sub-GHz radio that transmits the same frames as the original remote.
- Fans: Greenhouse, Living Room, Bedroom.
- Lights: the remote has a light button and its LCD shows light on/off, but the light button does nothing on any of the three fans. Either the fans have no light kits or the receivers' light outputs aren't wired. Plan on fan-only unless Ben says otherwise.

## 2. Hardware on hand

| Item | Qty | Source / date | Notes |
|---|---|---|---|
| ESP32-H2-DevKitM-1-N4 | 3 | Digi-Key order 83224871, 2023-09-18 | 4 MB flash. 802.15.4 (Thread/Zigbee) + BLE 5. No Wi-Fi. |
| CC1101 module, Elecrow SKU WRF11010R ("433MHz RF Transceiver") | 4 | Elecrow order 201693, 2023-10-25 | Chip covers 300-348 MHz; module's matching/antenna is tuned for 433, so expect reduced output at 304. Ben has located these. |
| Flipper Zero | 1 | Flipper order 261576 | Used for all captures. Can also replay saved .sub files as a known-good transmitter. |
| HiLetgo 315 MHz TX/RX kit (FS1000A / XY-MK-5V style) | 1 | unknown | Not useful: SAW resonator locks it to 315 MHz, ~11 MHz off. |
| Home Assistant SkyConnect | 1 | ameriDroid, Feb 2023 | Can act as a Thread radio for Home Assistant (OTBR) if HA is used. |
| Google Nest Hub (2nd gen) | 1 | Google Store | Thread border router and Matter controller via Google Home. |
| Raspberry Pi 4 (4 GB) | 3 | Adafruit, 2024-07 | Possible HA / OTBR host. |
| Breadboards, DuPont wires | several | Adafruit, Amazon | |

Still unknown: which Matter ecosystem Ben actually uses day to day (Google Home, Apple Home, Home Assistant). Ask before commissioning tests.

Optional purchases if needed: 315 MHz-tuned CC1101 modules for better range; nothing else is required.

## 3. The remote

- FCC ID: CHQ8BT7098T. Grantee: Rhine Electronics Co Ltd (Taiwan). Model 7098T (7099T variant). Granted 1999-10-14. https://fccid.io/CHQ8BT7098T
- Carrier: 303.904 MHz per the grant. Flipper captures were taken at 304.25 MHz and decoded cleanly; related Rhine remotes are documented at 303.875 MHz.
- Power: 9V battery.
- PCB silkscreen: "RHINE uc7098t ver.6 / uc7099t ver.6 / 92.11.5", "HL2-V0c 0412". Chip-on-board MCU under a black blob drives the LCD. Metal-can part marked S443 (likely a crystal/resonator), 4-position DIP switch.
- UI: one fan button and one light button. The fan button cycles off -> low -> medium -> high -> off. The LCD tracks fan and light state (6-segment bar labeled LOW/MED/HIGH).
- The photographed remote has DIP 0001 (switches 1-3 off, 4 on; "ON" is up), which is the Living Room fan.

### DIP codes (from Ben's handwritten card, read as switches 1 2 3 4)

| Fan | DIP |
|---|---|
| Greenhouse | 1001 |
| Living Room | 0001 |
| Bedroom | 1100 |

The card also has a crossed-off list of 4-bit codes, apparently from brute-forcing the Greenhouse code earlier.

### FCC test report findings (report ETC ET88R-08-048, scanned, 24 pages)

Read visually from the scanned PDF at https://fccid.io/CHQ8BT7098T/Test-Report/6-61402. The PDF itself is at `https://fccid.io/m/a3945cf1c0e8afe8bfbb95495cb7eec49dab7d882295b18a9a8a20a51cb31047.pdf`; fccid.io blocks plain fetches, but it loads in a real browser.

- Pulse train period: 34.577 ms. Total "on" time per train: 13.17 ms.
- Duty factor formula on the appendix page: ((16 x 0.69 ms) + (6 x 0.355 ms)) / 34.577 ms = -8.3 dB. That is 16 long pulses and 6 short pulses per frame.
- Spectrum analyzer markers measured pulse widths of 688.889 us and 355.555 us.
- Activation: transmits while pressed, stops within 5 s of release.
- The report describes the wall-mount variant (7099T) with "Fan" and "Rev" buttons plus a light dimmer button.

## 4. Decoded protocol

Decoded from Ben's Flipper RAW captures (preset `FuriHalSubGhzPresetOok650Async`, 304.25 MHz). Every capture contained one 22-bit frame repeated about 47 times with no variation (one capture had a single corrupted frame).

### Line coding

- Each bit is a high pulse then a low:
  - `1` = long high (~739 us) + short low (~358 us)
  - `0` = short high (~369 us) + long low (~726 us)
- Bit period is about 1.1 ms, which is 1/3 or 2/3 duty, the same scheme as the Holtek HT12E family.
- After the 22nd bit's high pulse, the line stays low for about 9.1 ms (median 9138 us) before the next frame. That gap replaces the last bit's normal low.
- Frame repeat is about 33 ms, consistent with the FCC's 34.6 ms.
- The Living Room "low" frame has exactly 16 ones and 6 zeros, which matches the FCC duty-cycle formula.

Measured medians across all captures: high short 369 us, high long 739 us, low short 358 us, low long 726 us, gap 9138 us.

### Frame layout (22 bits, first bit transmitted first)

```
bit:  0  1-3  4-7   8-13    14  15-16  17  18-21
      0  111  ADDR  111111  0   SPEED  1   CHECKSUM
```

- ADDR: the DIP code sent switch 4 first. Card 0001 goes out as `1000`; card 1100 goes out as `0011`. Card 1001 is a palindrome, so it goes out as `1001`.
- Bits 8-13: `111111` in every capture. Unknown purpose; the light state is the best guess, since the light didn't change during these captures.
- SPEED (bits 15-16): absolute, not "next". `11` = low, `10` = high. `00` and `01` are medium and off in some order (see open questions).
  - Correction (2026-11-21, tested on the Living Room fan): `11` = off, `10` = high, `01` = medium, `00` = low. See STATUS.md.
- Bit 17 was `1` in every capture.

### Captured frames

| Capture file | Fan | Frame |
|---|---|---|
| Living_low.sub | Living 0001 | `0111100011111101111101` |
| Living_med1.sub | Living 0001 | `0111100011111100011010` |
| Living_med2.sub | Living 0001 | `0111100011111100111011` |
| Living_fan_top.sub (high) | Living 0001 | `0111100011111101011100` |
| Bed_low.sub | Bed 1100 | `0111001111111101110010` |
| Bed_med1.sub | Bed 1100 | `0111001111111100011111` |
| Bed_med2.sub | Bed 1100 | `0111001111111100110000` |
| Bed_high.sub | Bed 1100 | `0111001111111101010001` |

Ben's labels mean "the state the fan went to after the press". There is no capture labeled "off", and there are two labeled "med", so one of the med captures is probably actually off.

### Checksum (4 bits, bits 18-21)

A formula found by brute-force search that fits all 8 frames:

```
checksum = (b0 + N(1..4) + N(5..8) + N(9..12) + N(13..16) + 8*b17 + 11) mod 16
```

N(i..j) is the 4-bit value of those bits, first bit as MSB. It's equivalent to the negated nibble sum of the inverted data with nibbles aligned at bit 1.

Caveat: only two addresses were available, so other formulas could fit the same data. The Greenhouse predictions below are the test.

| Greenhouse 1001 | Predicted frame |
|---|---|
| speed 00 | `0111100111111100011100` |
| speed 01 | `0111100111111100111101` |
| speed 10 (high) | `0111100111111101011110` |
| speed 11 (low) | `0111100111111101111111` |

If these fail, capture the Greenhouse remote with the Flipper and refit. Replaying captured frames works regardless of the checksum.

### Related prior art (useful sanity checks)

- Hampton Bay UC7078T, also Rhine: LIRC config at https://winlirc.sourceforge.net/remotes/hampton_bay/UC7078T. 303.875 MHz, header 400/300, one 700/300, zero 300/700, absolute codes (FAN_HIGH 0x02, FAN_MED 0x04, FAN_LOW 0x08, FAN_OFF 0x20, LIGHT_UP 0x48, LIGHT_DOWN 0x40). Different bit layout, same timing family.
- Hampton Bay fan RF/MQTT bridge with CC1101: https://community.home-assistant.io/t/hampton-bay-fan-rf-mqtt-bridge/205589 (mentions that DIP settings can shift the carrier slightly on some remotes).
- ESPHome CC1101 at 303.875 MHz with a Minka-Aire fan: https://community.home-assistant.io/t/esphome-cc1101-success-with-minkaaire-ceiling-fan-303-875-mhz/1012700
- Older Harbor Breeze thread (2017, unsolved, confirms ~304 MHz): https://community.home-assistant.io/t/harbor-breeze-ceiling-fan-control/10358

## 5. Open questions (in priority order)

1. Which of speed codes `00` and `01` is off and which is medium? Test with `fan 0001 00` and `fan 0001 01`, or replay `Living_med1.sub` from the Flipper while watching the fan.
2. Does the checksum formula hold for a third address? Test with the Greenhouse predictions.
3. Which carrier works best: 303.875, 303.9 or 304.25 MHz? The Flipper decoded fine at 304.25; the receivers probably have a few MHz of bandwidth.
4. What do bits 8-13 mean? Only matters if a fan has a working light.
5. How many repeats does a receiver need? The remote sends ~47 per press when held; the code defaults to 10.
6. Range: can one CC1101 placed centrally reach all three fans, especially the Greenhouse? If yes, one ESP can serve all three.

## 6. Caveats in the untested firmware (hb_fan_rf.zip)

Written without ESP-IDF available, so it has never been compiled. Only `hb_fan_frame.c` was built and tested (with host gcc, `-Wall -Wextra -Werror`, all 8 captures pass).

- Component names `esp_driver_spi`, `esp_driver_rmt`, `esp_driver_gpio` need ESP-IDF v5.3+. On older IDF, use `driver`.
- `rmt_copy_encoder_config_t enc = {};` uses an empty initializer (a GCC extension in C). Fine on IDF's GCC; change it if it warns.
- `cc1101.c` uses `esp_rom_delay_us` (from `esp_rom_sys.h`) and `ESP_RETURN_ON_ERROR` (from `esp_check.h`).
- IOCFG0 is set to 0x0D, copying the Flipper preset. In async mode GDO0 is the TX data input, but in IDLE the CC1101 may drive GDO0 as an output while the RMT also drives it. If you see glitches or the radio misbehaves, try IOCFG0 = 0x2E (high impedance), or add a ~1 kOhm series resistor.
- PATABLE `{0x00, 0xC0}` is the common ~+10 dBm setting; TI's power tables differ slightly by band, so tune it if range is short.
- TEST0 = 0x0B is the low-band VCO setting (below ~323 MHz).
- FREQ word for 303.9 MHz is 0x0BB03F (verified: 303.899994 MHz).
- SPI runs at 4 MHz without DMA (transfers are at most 9 bytes).
- RMT: 1 MHz resolution, 48 memory symbols (the H2's per-channel block); each frame is 22 symbols. Repeats are queued `rmt_transmit` calls with queue depth 4, then `rmt_tx_wait_all_done`.
- Pin choice (SCK 4, MOSI 5, MISO 0, CS 1, GDO0 10, GDO2 11) avoids the H2 strapping pins, the onboard RGB LED (GPIO8), UART0 (23/24) and USB (26/27). Verify against the DevKitM-1 header silkscreen.
- The console uses `esp_console_new_repl_uart` on UART0 (the DevKitM-1's USB-UART port).

## 7. Matter phase (not started)

- Use esp-matter on ESP-IDF; it officially supports the ESP32-H2 (https://docs.espressif.com/projects/esp-matter/en/latest/esp32h2/developing.html). Arduino's MatterFan API (https://docs.espressif.com/projects/arduino-esp32/en/latest/matter/ep_fan.html) has no documented H2/Thread support, so avoid it.
- Transport: Thread (the H2 has no Wi-Fi), commissioned over BLE. The units are USB-powered, so they can be full Thread devices or routers rather than sleepy end devices.
- Device model: the Matter Fan device type with the Fan Control cluster, FanModeSequence Off/Low/Med/High. Map Matter writes straight to absolute frames.
- Topology options:
  - One H2 per fan (the original plan).
  - One H2 as a Matter bridge (Aggregator + 3 Fan endpoints), since each fan is just a different 4-bit address on the same frequency. Only the Greenhouse might need its own unit for range.
- State drift: there is no feedback from the fan, and the physical remote can change state behind Matter's back. Mitigation: wire GDO2 and have the CC1101 receive in between transmissions, decode the remote's frames, and update the Matter attributes. The decoder is the same frame format in reverse.
- Flash: the boards have 4 MB. esp-matter on the H2 fits, but check the partition table, especially if you want OTA.
- Controllers available: Nest Hub (Google Home), SkyConnect + Home Assistant (needs an OTBR host such as one of the Pi 4s), and possibly Apple Home. Confirm with Ben which one to target.

## 8. Analysis scripts used (to reproduce)

Decode a Flipper RAW .sub file into frames:

```python
import sys, glob, collections
def load(p):
    v = []
    for line in open(p):
        if line.startswith('RAW_Data:'):
            v += [int(x) for x in line.split(':', 1)[1].split()]
    return v
def frames(v):
    m = []
    for x in v:  # merge consecutive same-sign durations
        if m and (x > 0) == (m[-1] > 0): m[-1] += x
        else: m.append(x)
    out, cur = [], []
    for x in m:
        if x < 0 and -x > 5000:
            if cur: out.append(cur); cur = []
            continue
        cur.append(x)
    if cur: out.append(cur)
    res = []
    for f in out:
        hs = [x for x in f if x > 0]; ls = [-x for x in f if x < 0]
        if 15 <= len(hs) <= 30 and all(200 < h < 1000 for h in hs) and all(200 < l < 1000 for l in ls):
            res.append(''.join('1' if h > 540 else '0' for h in hs))
    return res
for p in sorted(glob.glob(sys.argv[1])):
    print(p, collections.Counter(frames(load(p))).most_common(3))
```

The checksum was found by brute-forcing nibble alignments (offset 0-3), bit order, inversion, and sum/xor/negated-sum, looking for a constant offset across all 8 frames. Only the formula in section 4 fit, in two equivalent forms.

## 9. Working preferences for this project

- Present a plan before implementing anything beyond a small edit.
- In anything written for other people: no emoji, no em-dashes.
- Ben often dictates by voice, so read messages allowing for transcription errors ("high let go" = HiLetgo, "ESP32IF" = ESP-IDF).
- Use the personal GitHub account "Carlson Dev" for this project, not the work account.
