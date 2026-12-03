# Custom bridge board: feasibility and architecture

Goal: replace the ESP32-H2-DevKitM-1 + Elecrow CC1101 perfboard sandwich with one purpose-built, factory-assembled board (JLCPCB or PCBWay), qty 5 to 10, running firmware written only for this.

Short answer: very doable, and the cheapest path is also the lowest-risk one. Keep the exact silicon pair the firmware already runs on (ESP32-H2 + CC1101), but as a pre-certified H2 module plus a chip-down CC1101 with a proper 315 MHz match, USB-C power and native USB flashing on one 2-layer board. Firmware changes are limited to `hb_board_pins.h`.

## What the radio has to do

From the firmware (`components/hb_rf`):

| Item | Value | Source |
|---|---|---|
| Carrier | 303.9 MHz (Flipper captures at 304.25 MHz also work) | `HB_CARRIER_HZ`, `flipper_sub_files/` |
| Modulation | OOK, PWM bits: '1' = 735 us high + 365 us low, '0' = 365 + 735 | `hb_fan_frame.h` |
| Frame | 22 bits, ~9.1 ms gap, sent repeated (10x per step in test mode) | `hb_fan_frame.h`, `hb_fan_tx.c` |
| TX | GDO0 driven by RMT (async serial mode), PATABLE 0xC0 (~+10 dBm) | `cc1101.c`, `hb_fan_tx.c` |
| RX | Continuous async OOK on GDO2, edge-timed in software, so the bridge follows the physical remote | `hb_fan_rx_decode.c`, `fan_rf.c` |
| 2.4 GHz side | Matter over Thread (OpenThread, FTD), BLE commissioning (NimBLE) | `matter/sdkconfig.defaults*` |
| Flash | 4 MB (two 1.9 MB OTA slots + evlog) | `matter/partitions.csv` |

The continuous sub-GHz RX is the requirement that decides the architecture. Thread (as a router, which a USB-powered node should be) needs the 2.4 GHz receiver on nearly all the time, and following the remote needs the 304 MHz receiver on all the time. That means two radios that receive at once.

## Candidate architectures

### A. ESP32-H2 module + CC1101 chip-down (recommended)

The current design, consolidated.

- Firmware: zero porting. Same IDF, same esp-matter, same RMT/GPIO paths. Only pin assignments change.
- Matter maturity: esp-matter on H2 is what is already working and certified by others as a Thread device.
- Radios: independent, both RX concurrently. No coexistence scheduling needed beyond what already exists.
- RF risk: 2.4 GHz is inside the pre-certified module (FCC ID covers it if the antenna keepout is respected). The sub-GHz side is TI's well-documented CC1101 315 MHz reference match, which is better than the current module (a 433 MHz-tuned board running at 304 MHz).
- Parts: ESP32-H2-MINI-1-N4 (LCSC C18203134, 4 MB, PCB antenna) or ESP32-H2-MINI-1U-H4 (C22470215, u.FL). Not the -N2: 2 MB does not fit the partition table. CC1101RGPR (C29953), both on JLCPCB's parts list.

### B. Single-chip sub-GHz + 2.4 GHz SoC (TI CC1352P7 / CC1354P10)

The only mainstream single chips with both a 287 to 351 MHz capable sub-GHz radio and 802.15.4 at 2.4 GHz. TI has a Matter SDK for CC1354P10.

- One RF core, time-shared by DMM. It can transmit a burst at 304 MHz between Thread activity, but it cannot listen to 304 MHz continuously while also being a Thread router. Either drop "follow the remote", or run Thread as a sleepy/minimal end device and duty-cycle sub-GHz RX, which would miss remote presses (a frame is ~26 ms).
- Async OOK RX with software edge timing (how `hb_fan_rx_decode.c` works) is not the native model; you would use proprietary-mode packet RX with the PWM bits treated as 3 chips each (1 = 110, 0 = 100) at ~2.7 kchip/s. Workable but new work.
- Firmware: full rewrite onto TI SDK + their Matter port. Only `hb_fan_frame.c` and the fan logic carry over.
- TI Matter on CC13xx/CC26xx is real but a much smaller community than esp-matter or nRF Connect, and the dual-band part has fewer reference designs.
- Chip-down 2.4 GHz and sub-GHz RF on one board, plus a dual-band or two-antenna layout. No pre-certified module that is cheap and in the JLC library.

Verdict: elegant on paper, loses a feature you use, and is the largest firmware and RF effort.

### C. Silicon Labs

- EFR32MG24 is 2.4 GHz only. EFR32FG23/FG25 are sub-GHz only. EFR32FG28 is sub-GHz + 2.4 GHz BLE, without 2.4 GHz 802.15.4, so no Matter over Thread to an Apple/Google border router.
- So a SiLabs design is MG24 + CC1101 (or MG24 + FG23), which is architecture D with a different SDK.

### D. nRF52840 / nRF54L15 + CC1101

- nRF Connect SDK Matter is the most mature Matter-over-Thread stack, and modules (e.g. Raytac, Fanstel) are pre-certified.
- Firmware: rewrite the CC1101 driver for Zephyr SPI, replace RMT TX with a timer/PWM or a GPIO-toggle work item, replace GPIO capture RX, rewrite the Matter app on the Zephyr Matter template. `hb_fan_frame.c`, `hb_fan_rx_decode.c` (logic) and `fan_logic.c` port as-is.
- Gains: lower idle power and better Thread radio, neither of which matters on USB power. Cost: module ~2x the H2 module, and the nRF modules are less consistently stocked at LCSC.

Verdict: a good choice for a battery product, not worth the port here.

### E. ESP32-C6 + CC1101

C6 adds Wi-Fi 6 to H2's Thread + BLE. No benefit for a Thread-only device, and Wi-Fi + Thread on one radio time-shares. Only interesting if you want a Wi-Fi Matter fallback.

### Sub-GHz chip alternatives

CC1101 is fine and active. If it ever goes short: Si4463 (119 to 1050 MHz, supports OOK) or CMT2300A (cheap, 127 to 1020 MHz). Both need driver work; the CC1101 needs none.

## Comparison

| | A: H2 + CC1101 | B: CC1354P10 | D: nRF + CC1101 |
|---|---|---|---|
| Follow remote (continuous 304 MHz RX) | yes | no, or degraded Thread | yes |
| Firmware port | pins only | full rewrite | most of it |
| Matter/Thread stack | esp-matter (in use) | TI Matter SDK | nRF Connect (most mature) |
| 2.4 GHz cert path | pre-certified module | chip-down | pre-certified module |
| JLC library availability | both parts stocked | varies | module varies |
| Rough BOM at qty 10 | ~$7 to 10 | ~$12 to 16 | ~$12 to 18 |

Prices are estimates, to be replaced by a real JLC quote.

## Proposed board (architecture A)

```
 USB-C (5 V, CC 5.1k) --ESD--+--> LDO 3.3 V (>=500 mA) --+--> ESP32-H2-MINI-1-N4
                             |                           |      | D+/D- (GPIO26/27): native USB Serial/JTAG, flash + console
     D+/D- <-----------------+                           |      | BOOT (GPIO9) button, RESET (EN) button
                                                         |      | WS2812 / RGB LED on GPIO8 (test mode uses it)
                                                         |      | SPI: SCK 4, MOSI 5, MISO 0, CS 1; GDO0 10, GDO2 11
                                                         |      v
                                                         +--> CC1101RGPR + 26 MHz XTAL (10 ppm)
                                                                 | balun/match + LC low-pass, 315 MHz values (TI ref design)
                                                                 v
                                                              u.FL or SMA edge + 315 MHz whip, or a helical footprint
```

Design notes:

- **Flashing:** the H2's USB Serial/JTAG on GPIO26/27 goes straight to the USB-C connector. No CP2102/CH340, no UART header needed (add a 3-pin UART0 test pad anyway for the console during bring-up).
- **Power:** USB-C sink only (two 5.1 kOhm CC pull-downs), TVS/ESD on VBUS and data (USBLC6-2SC6). LDO such as AP2112K-3.3 or ME6211; H2 + CC1101 TX peak is well under 150 mA. No mains on the board: a wall charger keeps the board out of the line-voltage safety question entirely.
- **2.4 GHz:** MINI-1 at a board edge with Espressif's antenna keepout (no copper under or beside the antenna, per the module datasheet). Or MINI-1U with u.FL if the enclosure is metal.
- **Sub-GHz:** CC1101 chip-down using TI's 315 MHz component values (CC1101 datasheet reference design / CC1101EM 315 MHz). Grounded exposed pad with a via array, decoupling at every VDD pin, short 50 Ohm CPW trace to the connector. End with an edge SMA or u.FL; a 315 MHz quarter-wave whip (~24 cm) or a commercial 315 MHz rubber duck will out-range the current spring. An optional footprint for a helical spring keeps the small enclosure option.
- **Two-antenna spacing:** put the antennas at opposite ends of the board. 304 MHz and 2.4 GHz are far apart; the CC1101's LC low-pass already attenuates its harmonics.
- **Size:** about 25 x 45 mm on 2 layers (4 layers optional for a cleaner RF ground, small cost difference at JLC).
- **Mounting:** 2 M2.5 holes, and USB-C and the sub-GHz connector on opposite edges like the perfboard plan.
- **Pins:** keep the current assignments in `hb_board_pins.h` if routing allows, since nothing then changes in firmware. They already avoid the H2 strapping pins, LED, BOOT, UART0 and USB. If routing pushes a change, update `hb_board_pins.h`, the README wiring table and this doc together.

## Fan address: DIP switches or firmware

Keep it in firmware. The 4-bit address is already an NVS setting (`hbfan_config.cpp`, key `dip`, set from the console), and the RX path already decodes the address out of every remote frame (`hb_frame_parse`). That makes a "learn" mode nearly free: hold BOOT, press any button on that fan's remote, and the bridge stores the address it just heard. No laptop, no matching switch positions by eye, and it can't drift from the remote's setting.

A hardware DIP would cost 4 GPIOs and creates two sources of truth with NVS, so rev A (`hw/`) has none; those GPIOs went to the status LEDs instead.

## Certification

- 2.4 GHz: covered by the module's FCC/IC/CE grant as long as the antenna and layout follow Espressif's integration guide.
- Sub-GHz: a chip-down transmitter is an intentional radiator under FCC Part 15 (15.231 periodic, or 15.209 limits). For a handful of units you build for your own use and don't market, 47 CFR 15.23 (home-built devices, up to five units, not for sale) applies, with the expectation of good engineering practice. Past personal use, or if you sell any, it needs a real certification (a pre-certified sub-GHz module would only partly help since none are cheap at 315 MHz).
- Matter: not certifying. Uncertified devices commission fine in Apple Home and Google Home with a "not certified" prompt, which is the current behaviour too.

## Cost and ordering (qty 5 to 10, estimates)

| Item | Per unit | Notes |
|---|---|---|
| ESP32-H2-MINI-1-N4 | ~$2.5 to 3.5 | extended part fee ~$3 per order line at JLC |
| CC1101RGPR | ~$1.5 to 3 | extended part |
| 26 MHz XTAL, match passives, LDO, USB-C, ESD, buttons, LED | ~$1.5 to 2.5 | mostly basic parts |
| u.FL/SMA | ~$0.3 to 1 | antenna itself extra, ~$2 to 5 |
| PCB, 2 layer | ~$0.5 to 1 | 5 or 10 boards ~$5 to 10 total |
| Assembly | | setup ~$8 to 25, plus stencil, plus per-joint fees |

Ballpark: $100 to 180 for 5 to 10 assembled boards with shipping and antennas. That is an estimate only; the real number comes from the JLC quote once the BOM and CPL exist. No order is placed without Ben approving a specific quote.

## Firmware impact

- `hb_board_pins.h`: pins, if they move.
- Test-mode LED: if the board uses a single-color LED instead of a WS2812, adjust `main/test_mode.c`'s LED calls.
- Add the remote "learn" mode for the fan address (see above).
- Optional: add a board-revision define so one tree builds for the DevKit perfboard and the custom board.
- Matter app, frame code, RX decode, evlog: unchanged.

## Risks

- CC1101 match at 304 MHz: follow TI's 315 MHz values exactly and check with a quick conducted measurement (or Flipper/SDR RSSI comparisons against the perfboard unit). The 315 MHz match covers 303.9 MHz.
- JLC stock of the H2 module and CC1101 at order time; check both before finalising.
- First spin RF layout: plan on one spin of 5 boards before the 10-unit run.

## Status

The board (Fan Bridge v1.0) is designed: see `hw/README.md` (KiCad 7 project, JLC BOM/CPL/Gerbers). The sections above are the original plan; where the built design differs, `hw/README.md` wins. The differences:

- Module: ESP32-H2-MINI-1-H4S (C47967030), which replaces the end-of-life MINI-1-N4 (C18203134) on the same footprint (Espressif PCN20250104).
- LEDs: three discrete LEDs on GPIO12/13/22 instead of the WS2812.
- Sub-GHz connector: edge-launch SMA (BWSMA-KE-P001, C496550) on the right edge, so the board needs JLC Standard PCBA. No u.FL or helical footprint. The RF traces are a few mm long, so they are treated as lumped, not as 50 Ohm CPW.
- Size and edges: 40 x 44 mm, 2 layers. USB-C is on the bottom edge and the SMA on the right edge, not opposite edges.
- Tooling: KiCad 7, not 8.
- Pins: the board keeps the breadboard pins (MISO 0, CS 1, GDO0 10). The perfboard later moved to MISO 1, CS 22, GDO0 12, which is what `hb_board_pins.h` holds now, so the firmware needs a per-board pin set.

## Recommendation

Go with architecture A. Next step is a KiCad project under `hw/` (schematic, 2-layer layout, JLC BOM and CPL using LCSC part numbers), with the pin map checked against `hb_board_pins.h`. Then a JLC quote for 5 assembled boards for Ben to approve or not.
