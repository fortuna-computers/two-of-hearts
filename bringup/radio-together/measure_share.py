"""Measure the Nano's Wi-Fi with a Bluetooth keyboard connected and the C6's radio shared in other
ways, with bringup/radio-together. The C6 needs its firmware of MODE=trial (main/share.h).

Usage: python measure_share.py <port> [seconds]
  seconds  of each direction, 8 without it.
Someone must connect the keyboard when a STEP line asks; the rest, some 5 minutes, needs nobody.
During each download it also shows what this PC's side of the connection says (ss).
Exit status: 0 on "RESULT: ok": no wrong byte, no lost connection, the video always in time.
"""
import re
import subprocess
import sys
import threading

import serial

import measure
from measure import wifi
from measure_keyboard import PINGS, measured

MODES = ("usual", "prefer Wi-Fi", "Bluetooth on standby", "no slices")
# The keyboard is asked for its name, which costs nothing (2.4f) and shows if its link still works.
CASES = tuple((mode, "ask 0 0") for mode in range(len(MODES))) * 2 + ((0, "off 0 0"),)
FIELDS = r"(rtt:\S+|cwnd:\S+|retrans:\S+|delivery_rate \S+|rwnd_limited:\S+|sndbuf_limited:\S+)"


class TcpWatch(threading.Thread):
    """What the kernel says of the connection to the board, the last time it was still open."""

    def __init__(self, address):
        super().__init__()
        self.address = address
        self.last = ""
        self.stopping = threading.Event()

    def run(self):
        command = ["ss", "-tinH", "dst", f"{self.address}:{wifi.DATA_PORT}"]
        while not self.stopping.wait(1):
            shown = subprocess.run(command, capture_output=True, text=True).stdout
            self.last = " ".join(re.findall(FIELDS, shown)) or self.last

    def stop(self):
        self.stopping.set()
        self.join()
        print(f"  this PC's side: {self.last}", flush=True)


def test(log, seconds):
    stream = wifi.Stream()
    log.wait_ready()
    commands = wifi.Commands(log.address)
    cases = measure.Cases(log.address)

    def transfer(direction):
        return wifi.transfer(log.address, commands, stream, direction, seconds, slow_fails=False)

    def speeds_and_ping():
        ok = transfer("send")
        watch = TcpWatch(log.address)
        watch.start()
        try:
            ok = transfer("receive") and ok
        finally:
            watch.stop()
        wifi.ping(log.address, PINGS)
        return ok

    ok = True
    for mode, keyboard in CASES:
        print(f"\ncase {MODES[mode]}, keyboard {keyboard.split()[0]}", flush=True)
        for command in (f"KEYBOARD {keyboard}", f"SHARE {mode}"):
            cases.send(command)
            cases.answer("GO")
        ok = measured(cases, speeds_and_ping) and ok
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
    seconds = int(sys.argv[2]) if len(sys.argv) == 3 else 8
    with serial.Serial(sys.argv[1], wifi.BAUD, timeout=0.1) as port:
        wifi.reset(port)
        log = measure.Log(port)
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
