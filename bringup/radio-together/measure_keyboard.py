"""Measure what a connected Bluetooth keyboard costs the Nano's Wi-Fi, and if a longer interval of its
connection helps, with bringup/radio-together. The card is idle and Bluetooth searches nothing.

Usage: python measure_keyboard.py <port> [seconds]
  seconds  of each direction, 10 without it.
Someone must connect the keyboard when a STEP line asks; the rest, some 6 minutes, needs nobody.
Exit status: 0 on "RESULT: ok": no wrong byte, no lost connection, the video always in time. Speeds
are only shown. The commands are described in main/cases.h and ../wifi/main/server.h.
"""
import re
import sys

import serial

import measure
from measure import wifi

PINGS = 50

# Name, state of the keyboard, interval in microseconds, turns it may skip. None: what it chose.
WITH_KEYBOARD = (
    ("B, connected", "on", None, 0),
    ("C, asked ten times a second", "ask", None, 0),
    ("D, every 50 ms", "on", 50000, 0),
    ("E, every 15 ms, may skip 20", "on", 15000, 20),
)
# Twice, since the Wi-Fi alone varies.
CASES = WITH_KEYBOARD * 2 + (("A, no keyboard", "off", 0, 0),)


class Log(measure.Log):
    """Also keeps what the last "connection:" line says."""

    def __init__(self, port):
        super().__init__(port)
        self.interval = None

    def take(self, line):
        super().take(line)
        found = re.match(r"connection: every ([\d.]+) ms, the keyboard may skip (\d+)", line)
        if found:
            self.interval = round(float(found[1]) * 1000), int(found[2])


def measured(cases, run):
    """Runs it between START and STOP. True if both it and the board are content."""
    cases.send("START idle quiet")
    cases.answer("GO")
    ok = run()
    cases.send("STOP")
    return cases.answer("DONE")[0] == "ok" and ok


def test(log, seconds):
    stream = wifi.Stream()
    log.wait_ready()
    commands = wifi.Commands(log.address)
    cases = measure.Cases(log.address)

    def transfer(direction, duration):
        return wifi.transfer(log.address, commands, stream, direction, duration, slow_fails=False)

    def speeds_and_ping():
        ok = transfer("send", seconds)
        ok = transfer("receive", seconds) and ok
        wifi.ping(log.address, PINGS)
        return ok

    ok = True
    chosen = None
    for name, state, interval, skips in CASES:
        print(f"\ncase {name}", flush=True)
        if interval is None:
            interval, skips = chosen or (0, 0)
        cases.send(f"KEYBOARD {state} {interval} {skips}")
        cases.answer("GO")
        ok = measured(cases, speeds_and_ping) and ok
        chosen = chosen or log.interval  # the first case ran with the keyboard's own
        log.check()
    cases.send("END")
    ok = cases.answer("DONE")[0] == "ok" and ok
    if log.lost:
        raise wifi.Failure(f"connections fell {log.lost} times")
    if not log.keyboard:
        raise wifi.Failure("measured without a keyboard")
    return ok


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    seconds = int(sys.argv[2]) if len(sys.argv) == 3 else 10
    with serial.Serial(sys.argv[1], wifi.BAUD, timeout=0.1) as port:
        wifi.reset(port)
        log = Log(port)
        log.start()
        try:
            ok = test(log, seconds)
        except (wifi.Failure, OSError) as failure:
            print(f"FAILED: {failure}")
            ok = False
        log.stop()  # before the port closes under it
        print(f"RESULT: {'ok' if ok else 'failed'}", flush=True)
        return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
