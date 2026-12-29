"""Measure the Nano's Wi-Fi while the card, the video and a Bluetooth keyboard are in use, with
bringup/radio-together.

Usage: python measure.py <port> [seconds]
  seconds  of each case, for a quick look; without it they take the time a reliable answer needs.
Exit status: 0 on "RESULT: ok": no wrong byte over the Wi-Fi or on the card, no lost connection, the
video always in time, and a keyboard connected all along. Speeds are only shown. The commands are
described in main/cases.h and ../wifi/main/server.h.
"""
import pathlib
import socket
import sys

import serial

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "wifi"))
import pc as wifi  # noqa: E402

CASES_PORT = 5002
wifi.READY_TIMEOUT_S = 540  # the board waits up to 8 minutes for the keyboard
wifi.TIMEOUT_S = 60  # a slow transfer empties its buffers for long, and must show its speed
TIMEOUT_S = 60  # a STOP waits for a whole file to be written and read

# What the card does, whether Bluetooth searches, the Wi-Fi's direction (the Nano's), seconds.
CASES = (
    ("idle", "quiet", "both", 30),
    ("write", "quiet", "receive", 60),
    ("read", "quiet", "send", 60),
    ("read", "quiet", "both", 60),
    ("write", "quiet", "both", 60),
    ("idle", "search", "both", 30),
    ("read", "search", "both", 60),
)


class Log(wifi.Log):
    def __init__(self, port):
        super().__init__(port)
        self.keyboard = False

    def take(self, line):
        super().take(line)
        if line == "KEYBOARD yes":
            self.keyboard = True


class Cases(wifi.Commands):
    def __init__(self, address):
        self.socket = socket.create_connection((address, CASES_PORT), TIMEOUT_S)
        self.lines = self.socket.makefile("r", encoding="ascii")


def run_case(address, commands, cases, stream, case):
    card, bluetooth, direction, seconds = case
    print(f"\ncase: card {card}, Bluetooth {bluetooth}, Wi-Fi {direction}", flush=True)
    cases.send(f"START {card} {bluetooth}")
    cases.answer("GO")
    ok = wifi.transfer(address, commands, stream, direction, seconds, slow_fails=False)
    cases.send("STOP")
    return cases.answer("DONE")[0] == "ok" and ok


def test(log, seconds):
    stream = wifi.Stream()
    log.wait_ready()
    commands = wifi.Commands(log.address)
    cases = Cases(log.address)
    ok = True
    for card, bluetooth, direction, usual in CASES:
        case = card, bluetooth, direction, seconds or usual
        ok = run_case(log.address, commands, cases, stream, case) and ok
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
    seconds = int(sys.argv[2]) if len(sys.argv) == 3 else None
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
