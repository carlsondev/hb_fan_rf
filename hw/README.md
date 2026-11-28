# hb_bridge rev A: board files

A 40 x 44 mm, 2-layer board: ESP32-H2-MINI-1-H4S + CC1101 (303.9 MHz OOK) + USB-C. All parts are on the top side and all have LCSC numbers, so JLCPCB can assemble the whole board. Architecture and reasoning: `docs/custom_board_feasibility.md`.

![PCB, top and bottom copper](../docs/hb_bridge_pcb.png)

Schematic: [hb_bridge_schematic.pdf](hb_bridge_schematic.pdf).

## Layout of this folder

| Path | What |
|---|---|
| `scripts/design.py` | Source of truth: parts, values, footprints, LCSC numbers, nets. Edit this. |
| `scripts/gen_sch.py` | design.py to `kicad/hb_bridge.kicad_sch` (KiCad 7). Label-connected: every pin has a net label. |
| `scripts/gen_pcb.py` | Schematic netlist to `kicad/hb_bridge.kicad_pcb`: placement, outline, GND pours, stitching vias. |
| `scripts/route.py` | DSN export for Freerouting, SES import, zone fill, DRC report. |
| `scripts/export_jlc.py` | Gerbers + drill zip, BOM and CPL for JLCPCB. |
| `kicad/` | Generated KiCad 7 project, plus `hb.pretty` (module footprint from Espressif's KiCad library, tact switch footprint). |
| `jlc/` | The files to upload to JLCPCB. |

## Regenerating

KiCad 7 (its bundled python for `pcbnew`), Java 17+ and Freerouting 1.9.0 (needs a display; `xvfb-run` works headless).

```
cd hw/scripts
python3 gen_sch.py ../kicad/hb_bridge.kicad_sch
kicad-cli sch export netlist -o ../kicad/hb_bridge.net ../kicad/hb_bridge.kicad_sch
/usr/bin/python3 gen_pcb.py                      # unrouted board
/usr/bin/python3 route.py export /tmp/hb_route
xvfb-run -a java -jar freerouting-1.9.0.jar -de /tmp/hb_route/hb.dsn -do /tmp/hb_route/hb.ses -mp 60
/usr/bin/python3 route.py import /tmp/hb_route   # writes /tmp/hb_route/drc.rpt
/usr/bin/python3 export_jlc.py ../jlc
```

DRC on the routed board: 0 unconnected, 0 clearance errors. The remaining items are silkscreen overlaps, two courtyard touches at the u.FL, and "footprint differs from library" notes caused by the generator resizing reference text.

## Design notes

- **Pins** match `components/hb_rf/include/hb_board_pins.h` (SCK 4, MOSI 5, MISO 0, CS 1, GDO0 10, GDO2 11); `design.check()` asserts it.
- **Sub-GHz front end:** TI's CC1101 315 MHz values (datasheet Table 21) in the 315/433 MHz balun + LC low-pass topology, Murata LQG15HS inductors as TI specifies. 26 MHz 12 pF crystal with 18 pF load caps. The RF traces are a few mm long, so at 304 MHz they are lumped; no controlled impedance is ordered. The antenna connector (J2) is an edge-launch SMA jack (BWSMA-KE-P001, C496550) on the right edge, so a 315 MHz SMA whip screws straight onto the board with no pigtail. JLC only places that part in Standard PCBA (it is wave soldered), not Economic.
- **2.4 GHz:** the module sits in the top-left corner with its antenna at the board edge and a no-copper keepout on both layers around it (Espressif's footprint keepout plus a board-level one). The part is the MINI-1-H4S, which replaces the end-of-life MINI-1-N4 (Espressif PCN20250104) on the same footprint. The "S" parts are chip revision v1.2, so build with an ESP-IDF release that supports it. JLC lists it as a pre-order; DigiKey stocks it, so it can come in through JLC's global sourcing or as a consigned part.
- **Power:** USB-C sink (5.1 k CC pull-downs), USBLC6-2SC6 ESD, AP2112K-3.3 LDO (600 mA). The H2's native USB Serial/JTAG is wired to the connector, so flashing and the console need only a USB cable.
- **Buttons:** RESET (EN) and BOOT (GPIO9). GPIO8 is pulled up (strap for download boot).
- **LEDs:** the DevKit's WS2812 on GPIO8 is gone (the 2020 part is out of stock at LCSC and needs 3.7 V minimum). Rev A has discrete red/green/blue on GPIO12/13/22, active high. The RF test app's LED code needs a small change for this board; the Matter app doesn't use the LED.
- **Fan address:** no DIP switch; the address stays in NVS, with a "learn from the remote" mode to add in firmware.
- **Test pads:** UART0 TX/RX, GND, 3V3.
- **Tact switch footprint** is drawn from the EasyEDA land pattern name (SW-SMD_4P-L5.1-W5.1-P3.70-LS6.5); the switch is wired across diagonal pads so it works whichever pad pairs are internally joined.

## Before ordering

- JLC's BOM matcher has confirmed every LCSC number (Nov 28). Three were fixed after that check: 6.8 pF (C1556 was 25 pF), 220 pF (C1603 was 0603 X7R) and the green LED (C72043 out of stock).
- In JLC's placement preview, check rotations of U1, U2, U3, U4, J1, J2, Y1 and the LEDs; KiCad and JLC disagree on some footprint zero orientations.
