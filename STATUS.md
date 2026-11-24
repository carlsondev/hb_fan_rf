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
1. Step 3 of the project: esp-matter firmware (plan presented 2026-11-21, decisions below).

Matter firmware decisions (2026-11-21):
- Controller: Apple Home. HomePods / Apple TVs are the Thread border routers; the Thread mesh already has many Eve switches.
- Topology: three units, one per fan (the fans are too far apart, with obstructions, for one board). Each unit is a plain Matter Fan device (one endpoint, no bridge), a USB-powered Thread router. One firmware image; each board stores its fan's DIP code in NVS, set once over the console.
- Kick-start: from off, low or medium sends high for about 3 s, then the target. The remote itself always passes through high from off (off -> high -> med -> low), so this matches its behavior.
- Repeats: 20 per command by default, configurable (the Greenhouse got 30).
- After reboot: restore the last state from NVS without transmitting.
- Later phase, not v1: receive the remote's frames on GDO2 so Matter follows the physical remote. GDO2 is insulated but left unattached until then.
- Check in step 1: esp-matter support for IDF v6.0.2 and the H2, and how Apple Home presents a Matter fan's speed (slider vs steps) before building the speed mapping.

Step 1 results (2026-11-21):
- esp-matter `release/v1.6.1` (recommends IDF v6.0.2) installed at `~/esp/esp-matter` with `./install.sh --no-host-tool`. Its stock `examples/all_device_types_app` builds for esp32h2 (one upstream connectedhomeip `-Wmaybe-uninitialized` warning, camera cluster), 2.0 MB app, 48% of its single 3.9 MB app partition free (that H2 partition table has no OTA slot).
- Commissioned to Apple Home over BLE with the test code 3497-011-2332 ("Uncertified Accessory", Add Anyway).
- Apple Home shows a continuous speed slider for a Matter fan, both with SpeedMax 100 and with SpeedMax 3 on a fresh pairing. It does not snap to steps.
- Each optional Fan Control feature becomes a control in Home: rocking shows "Oscillate", airflow direction shows a round arrow button. With only MultiSpeed (and Step) those disappear. Our firmware adds no rocking, wind or airflow direction. Home also showed a Manual/Auto mode switch on the first build; recheck on ours.
- Home writes repeatedly while the slider is dragged (about every 250 ms). The firmware must debounce (wait until writes stop, about 0.5 to 1 s) before transmitting RF.
- Plan: round any percent to the nearest of low/medium/high and report the rounded value back (33/66/100), then see whether the Home slider settles there.
Step 2 results (2026-11-21), our `matter/` app (`hb_fan_matter`):
- Built from the esp-matter light example's setup: one Fan endpoint, MultiSpeed only (SpeedMax 3, FanModeSequence OffLowMedHigh), DIP code in NVS via `matter esp hbfan dip <dddd>` (validated, survives reboot), BOOT held 5 s = factory reset, every Fan Control write logged. No RF yet. Zero build warnings. 1.6 MB, fits the light example's two 1.9 MB OTA slots (15% free).
- Apple Home with this app: only on/off and the speed slider. No Oscillate, direction button or Manual/Auto switch.
- What Home writes: tile on = `PercentSetting 100`; slider drag = `PercentSetting` every ~0.25 s with intermediate values, final value about 0.5 s after the finger stops; slider to zero = `PercentSetting 0`; tile off = `FanMode 0` (no percent write). No SpeedSetting writes seen. The slider does not snap.
- Only the attribute Home wrote reaches the app callback; step 3 sets FanMode / SpeedSetting / PercentCurrent itself.
- Off then on with the tile: slider set to 70%, tile off wrote `FanMode 0`, tile on wrote `FanMode 3` (High), not a percent. Home then showed 70%, because the step 2 app left `PercentSetting` at 70 when the fan went off. From a fresh state (PercentSetting 0), tile on wrote `PercentSetting 100` instead. Decision (Ben, 2026-11-21): resume the last speed. FanMode High/On while off turns the fan on at the last non-zero speed and keeps reporting it; with no saved speed, it turns on at high.
- esp-matter keeps PercentSetting / SpeedSetting volatile (`set_deferred_persistence` refuses them), so restoring state after reboot needs our own NVS record.
Step 3 results (2026-11-21): the Living Room fan is controlled from Apple Home through `hb_fan_matter`.
- Design: `fan_control.cpp` attaches a `FanControl::Delegate` on kServerReady (esp-matter v1.6.1 runs connectedhomeip's code-driven FanControlCluster, which applies the spec side effects: Off sets 0%, modes set 33/66/100, FanMode persists across reboot). The delegate turns each drive-state change into a target speed (`fan_logic.c`: 0 off, 1-49 low, 50-83 medium, 84-100 high) and requests it from `fan_rf.c`, which waits until no request has come for 1 s, kick-starts from off (high 3 s, then low/medium), and sends 20 repeats via `hb_fan_tx_send`. After settling, the rounded percent (33/66/100) is written back and the resume speed saved to NVS. Boot restores state and does not transmit. Host test `test/test_fan_logic.c`: 24/24 pass. Zero build warnings; 1.6 MB, 13% of the OTA slot free.
- Turn-on detection: once Off has set PercentSetting to 0, Apple Home's tile turns the fan on by writing PercentSetting 100 (not FanMode High). A FanMode High/On write, or a direct jump to 100, while off means "turn on" and resumes the last speed.
- Bugs found and fixed on the real fan: (1) turn-on resumed at 100% because only FanMode writes were checked; (2) the rounded percent was written back mid-drag because the debounce only restarted on a change of speed band. Now every update restarts it, and the board's own write-back is ignored.
- Verified on the Living Room fan: tile off; slider to a third (kick-start, then low); slider to two thirds (medium, settles at 66%, no snapping during the drag); tile off then on (kick-start, then resumes medium).
- Everyday-use test (rapid taps, slider flicks, Siri, remote): the fan always ended where the app said. One bug: a drag that stayed in the current speed band (low to 14% or 5%) left Home's slider at that value, because nothing changed except PercentSetting and Home appears to redraw only when PercentCurrent changes (hypothesis, consistent with the log: drags that changed speed always snapped). Fix: PercentCurrent follows the raw slider value while dragging and is set to 33/66/100 on settle, plus a forced report of both. Retested: 14% and 5% now snap back to 33%. The same-band case for medium was not retested.
Receive phase, experiment (2026-11-21), RF test app `rx [seconds]` and `gdo2` commands:
- GDO2 wired to GPIO 11. `gdo2` forces GDO2 low/high via IOCFG2 0x2F/0x6F and checks GPIO 11 follows (first try failed: socket not seated; reseated, OK).
- CC1101 in RX (async, IOCFG2 0x0D, Flipper preset) hears the Living Room remote at -39 to -54 dBm close, -60 to -74 dBm across the room / from the seat; background -102 dBm. GDO2 is silent between presses (0 edges/s); a nearby device later added ~230 edges/s at -98 dBm, which the decoder rejected (no false frames).
- Received pulse timings are clean: highs 350-400 us and 700-800 us, lows similar.
- Decoder (`hb_fan_rx_decode.c`, host test `test/test_rx_decode.c`: all 8 Flipper captures decode, 46-48 frames each, no wrong frames). A bit is the high pulse alone (long = 1): the real remote's lows pair with the next bit, unlike our transmitter (high then complementary low), which the fans accept anyway.
- Bit 14 is the light: 0 = light on, 1 = light off (remote display went to 100% then off on two light presses). The Flipper captures all had 0. Every frame carries the whole remote state: the light button resends the current speed with bit 14 flipped. Bits 8-13 stayed 111111 (possibly the dim level at 100%, untested). The checksum formula matched all 6 new frame types.
- The fan followed frames with bit 14 = 1, so its receiver ignores the light bit (no light kit).
- Frames are absolute: the remote sends its own display state, so a press can leave the fan unchanged when the remote's display and the fan disagree.
- `hb_frame_parse` accepts either bit 14 value and reports the light state (Ben approved). The transmitter still sends bit 14 = 0. `test/test_rx_decode.c` also checks the 5 live frames and a corrupted one.
- Integration rules (Ben, 2026-11-21): a received frame says what the remote asked for, not what the fan did. So: a press is applied only after its burst has been quiet for ~300 ms, using the last frame; it needs at least 2 identical frames; several presses in a row only apply the final state. Decided: no re-send. If the board missed the last press of a sequence, re-sending what it did hear would move the fan away from what the person just chose; a stale Home display is the lesser evil and clears on the next command. The remote in someone's hand is the authority. A press the board doesn't hear leaves Home stale until the next command. Revisit only if stale states turn out common.
- Integrated in `hb_fan_matter` (fan_rf.c): the radio sits in RX between sends (GPIO 11 edge ISR -> ring -> decoder in the RF task, interrupts off while transmitting). A press counts after 300 ms of quiet with at least 2 identical frames for this board's DIP; the last frame wins; it updates Home through fan_control.cpp `remote_work` (no transmission) and cancels a pending or kick-starting app request. The fan logic now also starts on kCommissioningWindowOpened, because an unpaired Thread board never gets kServerReady.
- Verified on the Living Room fan after re-pairing: remote high then off, each heard (47-48 frames) and shown in Home, nothing re-sent. Not yet tested on the fan: quick repeated presses, a remote press overriding a pending Home change, the light button. Retest those after soldering.
- Flashing the RF test app overwrites the Matter app's NVS (its app starts at 0x10000, where the Matter table puts `nvs`), so going back to `hb_fan_matter` needs an erase, a re-pair in Home and `matter esp hbfan dip 0001` again.
- Runbook: after removing the accessory in Home, the board stayed in a Home-opened pairing window with a random passcode, and re-adding with the test code failed (PASE error 38). Fix: `matter device factoryreset` on the console, then re-add. With the board advertising, add it in Home via "My Accessory Isn't Shown Here" and the code, not the generic "Matter Accessory" tiles.

Code review fixes (2026-11-22), not yet run on hardware:
- Radio recovery: `cc1101_config_ok()` checks CHIP_RDYn and reads back IOCFG2/IOCFG0/PKTCTRL0/MDMCFG2/FREND0/FREQ; `cc1101_restore()` resets and reloads. The Matter RF task checks every 10 s while idle and after any failed send, and keeps retrying if the chip was missing at boot.
- Failed sends: each step (kick or target) is retried 3 times, 2 s apart. If all fail, or the DIP is unset, Home reverts to what the fan is actually doing (same path as a remote press, nothing transmitted).
- Kick-start: a low/medium request during a kick keeps the full 3 s of high and only changes the final speed; nothing is sent while a newer request is still debouncing.
- Boot restore: the RF task saves the fan's actual speed to NVS (`state` key) whenever it changes (send or remote press). Boot restores from it and pushes it to the cluster, falling back to the persisted FanMode. PercentSetting is no longer used at boot (it is volatile and read 0).
- Receive: GDO2 ISR on an IRAM ISR service, reading the pin with `gpio_ll_get_level`, so edges keep their timestamps during flash writes. RX is re-entered every 5 min when idle (SIDLE -> SRX recalibrates the synthesizer). Ring overflows are logged.
- SPI: every CC1101 access takes a recursive lock (`cc1101_lock()`); a whole transmission holds it. MARCSTATE/RSSI are read until two reads agree (errata). `cc1101_set_frequency` rejects out-of-band values.
- RMT: the symbol buffer is static, and a timed-out transmission resets the channel before leaving TX.
- Pins live in `components/hb_rf/include/hb_board_pins.h` (changed for the perfboard on 2026-11-23, see Wiring; `docs/wiring_perfboard.svg` matches).
- Not changed on purpose: the 1-49/50-83/84-100 rounding (spec rounding would make Home's ~70% "two thirds" drag go to high), and "PercentSetting 100 while off = turn on" (Home's tile and "set to 100%" write the same thing, so they can't be told apart).
- Retest on the fan: normal sends, kick from off, remote press, a reboot while running (Home should keep the speed), pulling the CC1101 3V3 briefly (log should show the reload and the next send work).

## Logging (2026-11-21)

- On-device event log (`matter/main/evlog.c`): 16-byte records in a 96 KB `evlog` partition (0x3E8000, previously unused flash; adding it did not move NVS or affect pairing), about 6,000 records as a ring, kept across reboots and power loss. Records: boot (reset reason, boot number), restore, Thread attach/detach, commissioning events, every FanMode/PercentSetting/SpeedSetting write, drive state, resume, settle, Home-shows (remote or revert), kick, every send with attempt and result, already-at, give-up, remote presses and ignored bursts, radio recover/check failures, RX overflow, NVS errors, and a heartbeat every 15 min (Thread, radio, fabrics, free heap, RF task loop age; a large loop age means the RF task is stuck). Writes go through a queue to a low-priority task, so they never block the Matter thread or the RF task.
- Console: `matter esp hbfan log [n|all]` (default 100), `matter esp hbfan log clear`, `matter esp hbfan now` (boot number and uptime, to map log times to wall time).
- Host logger: `tools/serial_logger.py` saves every line the board prints, with wall-clock time, to `~/hbfan-logs/hbfan-YYYY-MM-DD.log`, reconnects on its own, and on each connect asks for `now` (`--dump` also saves the whole event log). Runs on the Mac or a Pi. Opening the port resets the board; harmless, it restores without transmitting.
- First audit (boot 3): set 100% from off, off, 100% again, off, 100%: all sends ESP_OK. Note that 100% while off resumes the last speed (Home sends the same value for the tile and for "set to 100%"), which can look like the 100% was ignored.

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

## Perfboard bring-up (2026-11-23)

Soldered unit (DevKit board MAC ...f7:6e:5e), RF test app, new pins (see Wiring):
- First power-up: no SPI response. `pinscan` (new RF test app command: edges plus pull-up/pull-down level on every free GPIO) showed all six wired GPIOs held low and no GDO0 clock: the module had no 3.3 V. The +3.3V wire had come off; reattached.
- After that: `info` 0x00/0x14 at 303.9 MHz, `gdo2` OK, `selftest` 8/8, a send to DIP 0000 returned ESP_OK.
- `rx 60` in the living room, Living Room remote: all 8 presses decoded (high, medium, low, off, twice), 381 valid frames, 0 invalid, 0 overflows. RSSI -70 to -81 dBm, background -102 dBm; a few dB below the breadboard's -60 to -74 from the seat (distance and spring orientation not recorded).
- TX on the real fan: `fan 0001 10 20` turned the Living Room fan to high (Ben watched it); `fan 0001 11 20` (off) returned ESP_OK.
- Matter app flashed and re-paired with real device info (vendor carlsondev, model Harbor Breeze RF Bridge, serial HBRF-<MAC>). Brick test: every off was sent as off.
- Resume removed (Ben, 2026-11-24): a slider flick to 100% from off sends the same lone PercentSetting 100 as Home's tile, and resume turned it into the last speed (seen: low, after a kick that looked like "off went to high"). Turning on now goes to whatever Home asked for; the tile turns on at high. This replaces the 2026-11-21 "resume the last speed" decision above.
- Not yet done: build plan step 7 (Thread check over a day) and the STATUS.md retests.

## Wiring (DevKitM-1 silkscreen labels)

The board's left pin row is labeled J2 and the right row J4 (Espressif's guide calls them J1 and J3).

| CC1101 pin | Board pin | Side |
|---|---|---|
| +3.3V | 3V3 | left |
| GND | G | left |
| CSN | 22 | right |
| SO | 1 | left |
| SCK | 4 | left |
| SI | 5 | left |
| GDO0 | 12 | right |
| GDO2 | 11 | right |

The soldered perfboard unit (2026-11-23) moved CSN from 1 to 22, SO from 0 to 1 and GDO0 from 10 to 12. The breadboard used CSN 1, SO 0, GDO0 10.

The CC1101 module's header is 2.0 mm pitch. It's connected with DuPont jumpers that have their plastic housings removed. If `info` ever reads 0x00 or 0xFF, reseat those sockets first.

Use the USB-C port labeled **UART** (console and flashing), not the one labeled USB.

### Hardware notes (2026-11-21)

- CC1101 module (Elecrow WRF11010R, no published drawing; measured): body 41.3 × 19.1 mm, coil side about 3.2 mm tall (crystal), spring about 22 mm. One row of 8 pins at 2.0 mm along the short end opposite the spring; black pin strip and long pins (about 7-9 mm) on the underside, short tips on the coil side. Printed pin order: **+3.3V, SI, SCK, SO, GDO2, GND, GDO0, CSN**. Wire by these labels.
- ESP32-H2-DevKitM-1 (Espressif v1.2 dimension drawing): 25.40 × 48.26 mm, chip antenna sticks out 5.40 mm, header rows 22.86 mm apart (9 perfboard holes), 2.54 mm pitch, pin 1 (3V3 left, G right) 1.27 mm from the antenna end, both USB-C ports at the other end. Useful pins: J1 pin 1 3V3, 3 GPIO0, 4 GPIO1, 9 GPIO4, 10 GPIO5; J3 pin 1 G, 4 GPIO10, 5 GPIO11, 7 GPIO12, 9 GPIO22.
- Second board (ESP32-H2 MAC ...f7:6e:5e) with a second CC1101 on Ben's old perfboard adapter: the module is alive (a full ~135 kHz clock on GDO0 seen with `probe`), but the adapter's header order does not match the module (GDO0 came out on header pin 5) and the contact through the adapter and breadboard is intermittent. Do not use that adapter.
- `probe` (RF test app) checks wiring without SPI: GDO0 clock (CC1101 power-up default), GDO2 level, and SO following CSN. Run it right after a power-up. Expect about 5,000 edges per 20 ms on a solid GDO0 connection.
- Build plan ("sandwich", smallest): perfboard the DevKit's footprint (11 × 20 holes), two full 15-pin female socket strips 9 holes apart, CC1101 coil side up between them under the DevKit with its pin row through a slot cut in the perfboard (about 2 × 16-17 mm), held with hot glue; 8 short wires on the underside from module pins to socket tails; Kapton on top of the module. Clearance: DevKit underside about 11 mm up when plugged in, module stack about 6.7 mm. Side clearance only about 0.6 mm per side; measure the sockets. Pictures: `docs/wiring_perfboard.png`, `docs/perfboard_slot.png`; interactive 3D model is a claude.ai artifact (not in the repo).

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
