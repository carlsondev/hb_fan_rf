#!/usr/bin/env python3
"""Record everything an hb_fan_matter board prints over its UART port, with wall-clock time.

Writes one file per day: <dir>/hbfan-YYYY-MM-DD.log, each line prefixed with local ISO time.
Reconnects on its own if the board is unplugged or reset. On every (re)connect it asks the board
for `matter esp hbfan now` (boot number and uptime), so the board's own event log
(`matter esp hbfan log`) can be mapped to wall time later. With --dump it also saves the whole
event log on every connect.

Runs anywhere with Python 3 and pyserial (macOS, a Raspberry Pi, ...):
    pip install pyserial
    python3 tools/serial_logger.py                     # auto-detects /dev/cu.usbserial-* or /dev/ttyUSB*
    python3 tools/serial_logger.py --port /dev/ttyUSB0 --dir ~/hbfan-logs --dump

Note: opening the serial port may reset the board (it did on the Mac). The board restores its
state without transmitting, so that is harmless, and the reset shows up in the log as a boot.
"""
import argparse
import datetime as dt
import glob
import os
import sys
import time

import serial


def find_port():
    for pattern in ("/dev/cu.usbserial-*", "/dev/ttyUSB*", "/dev/ttyACM*"):
        ports = sorted(glob.glob(pattern))
        if ports:
            return ports[0]
    return None


class DailyLog:
    def __init__(self, directory):
        self.dir = os.path.expanduser(directory)
        os.makedirs(self.dir, exist_ok=True)
        self.day = None
        self.f = None

    def write(self, text):
        now = dt.datetime.now()
        day = now.strftime("%Y-%m-%d")
        if day != self.day:
            if self.f:
                self.f.close()
            self.f = open(os.path.join(self.dir, f"hbfan-{day}.log"), "a", encoding="utf-8")
            self.day = day
        stamp = now.isoformat(timespec="milliseconds")
        for line in text.splitlines():
            self.f.write(f"{stamp} {line}\n")
        self.f.flush()


def run(args):
    log = DailyLog(args.dir)
    log.write(f"=== logger started (pid {os.getpid()}) ===")
    last_open_error = None  # logged once per distinct error, not on every 2 s retry
    while True:
        port = args.port or find_port()
        if not port:
            time.sleep(2)
            continue
        try:
            s = serial.Serial()
            s.port, s.baudrate, s.timeout = port, 115200, 0.2
            s.dtr = False
            s.rts = False
            s.open()
        except (serial.SerialException, OSError) as e:
            msg = f"cannot open {port}: {e}"
            if msg != last_open_error:
                log.write(f"=== {msg}; retrying every 2 s ===")
                last_open_error = msg
            time.sleep(2)
            continue
        last_open_error = None
        log.write(f"=== connected to {port} ===")
        asked_at = time.time() + 8  # give the board time to boot if opening reset it
        asked = False
        buf = b""
        try:
            while True:
                chunk = s.read(4096)
                if chunk:
                    buf += chunk
                    while b"\n" in buf:
                        line, buf = buf.split(b"\n", 1)
                        log.write(line.decode("utf-8", errors="replace").rstrip("\r"))
                if not asked and time.time() >= asked_at:
                    s.write(b"matter esp hbfan now\r\n")
                    if args.dump:
                        s.write(b"matter esp hbfan log all\r\n")
                    asked = True
        except (serial.SerialException, OSError) as e:
            log.write(f"=== disconnected: {e} ===")
            try:
                s.close()
            except Exception:
                pass
            time.sleep(2)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port (default: auto-detect)")
    ap.add_argument("--dir", default="~/hbfan-logs", help="where to write the daily log files")
    ap.add_argument("--dump", action="store_true", help="also save the board's whole event log on every connect")
    args = ap.parse_args()
    try:
        run(args)
    except KeyboardInterrupt:
        sys.exit(0)


if __name__ == "__main__":
    main()
