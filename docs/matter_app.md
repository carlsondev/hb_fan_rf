# Matter app (`hb_fan_matter`)

The firmware that runs on each bridge (`matter/`). One board per fan. Each board is a plain Matter Fan device (one endpoint, no bridge device type) and a USB-powered Thread router. One image serves all three fans; each board stores its fan's DIP code in NVS.

Controller in use: Apple Home, with HomePods and Apple TVs as Thread border routers.

## Build and flash

ESP-IDF v6.0.2 and esp-matter `release/v1.6.1` (installed with `./install.sh --no-host-tool`).

```
. ~/esp/esp-idf/export.sh
. ~/esp/esp-matter/export.sh
cd matter
idf.py set-target esp32h2
idf.py build
idf.py -p /dev/cu.usbserial-XXXX erase-flash flash monitor
```

Erase on the first flash, and after the RF test app has been on the board (it overwrites the Matter app's NVS). The image is about 1.7 MB in a 1.9 MB OTA slot (`matter/partitions.csv`).

## Per-board setup

1. Set the fan address from the console: `matter esp hbfan dip 0001` (the remote's DIP, switch 1 first). It is validated and survives reboots. `matter esp hbfan` shows the current settings.
2. Pair in Apple Home: Add Accessory, More options / "My Accessory Isn't Shown Here", then the test setup code 3497-011-2332. Home says "Uncertified Accessory"; choose Add Anyway. `matter onboardingcodes ble` prints the codes.
3. If re-adding after removing the accessory fails (PASE error 38), run `matter device factoryreset` and add it again. Holding BOOT for 5 s and releasing also factory-resets.

Home shows vendor "carlsondev", model "Harbor Breeze RF Bridge", hardware "Perfboard v1" or "Fan Bridge v1.0" (by board choice) and a serial `HBRF-<last 3 MAC bytes>` (written to the factory NVS namespace on first boot). VID/PID stay at the test values 0xFFF1/0x8000, because the example attestation certificate is issued for them.

A remote "learn" mode (hold BOOT, press the fan's remote, store the address it heard) is planned for Fan Bridge v1.0 but not written yet.

## Behavior

Fan Control cluster with MultiSpeed only (SpeedMax 3, FanModeSequence Off/Low/Med/High). Home shows an on/off tile and a continuous speed slider.

- Mapping: 0% off, 1 to 49% low, 50 to 83% medium, 84 to 100% high (`fan_logic.c`). After a send settles, the slider is set to 33, 66 or 100%.
- Debounce: Home writes about every 250 ms while the slider moves, so nothing is sent until writes have stopped for 1 s.
- Turning on goes to whatever Home asked for. The tile turns the fan on at high.
- Kick-start: low or medium from off sends high for 3 s first, as the remote does.
- Sends: 20 repeats per command. Each step is retried 3 times, 2 s apart. If all fail, or the DIP is unset, Home reverts to what the fan is actually doing.
- Following the remote: between sends the CC1101 sits in receive. A press counts after 300 ms with no frames and at least 2 identical frames for this board's DIP; the last frame of a burst wins. Home is updated, nothing is transmitted, and any pending Home change is cancelled. The remote in someone's hand is the authority.
- Boot: restores the last known fan speed from NVS and reports it to Home without transmitting.
- Radio health: the CC1101 configuration is checked every 10 s while idle and after a failed send, and reloaded if it was lost. Receive is restarted every 5 minutes to recalibrate the synthesizer.

## Event log and console

The app keeps an event log in a 96 KB `evlog` flash partition (about 6,000 records, kept across reboots): boots, Thread and commissioning events, every Fan Control write, sends and their results, remote presses, radio recoveries, and a 15-minute heartbeat.

| Command | What it does |
|---|---|
| `matter esp hbfan` | Show DIP, last speed and saved state. |
| `matter esp hbfan dip <dddd>` | Set the fan address. |
| `matter esp hbfan log [n\|all]` | Print the newest n records (default 100). |
| `matter esp hbfan log clear` | Clear the log. |
| `matter esp hbfan now` | Boot number and uptime, to map log times to wall time. |
| `matter device factoryreset` | Forget the pairing. |

`tools/serial_logger.py` saves everything the board prints, with wall-clock time, to `~/hbfan-logs/`, reconnects on its own and asks for `now` on each connect. `--dump` also saves the whole event log. Opening the port resets the board, which is harmless: it restores without transmitting.

## Source map

| File | What |
|---|---|
| `app_main.cpp` | Matter node and Fan endpoint, device info, serial number, console registration, BOOT reset. |
| `fan_control.cpp` | Fan Control delegate: turns attribute writes into a target speed and reports state back to Home. |
| `fan_logic.c` | Percent to speed mapping and kick-start rule (host-tested in `test/test_fan_logic.c`). |
| `fan_rf.c` | RF task: debounce, kick-start, sends with retries, receive and remote press detection, radio health. |
| `hbfan_config.cpp` | NVS settings (DIP, saved state) and the `hbfan` console command. |
| `evlog.c` | Persistent event log. |
