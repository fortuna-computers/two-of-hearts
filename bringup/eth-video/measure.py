"""Measure the Nano's Ethernet and its 960x540 video at the same time, with bringup/eth-video.

Usage: python measure.py <port> [look]
  look  draws lines and shapes instead of noise, for somebody to look for jumps and flicker,
        which can't be seen in noise.
Exit status: 0 on "RESULT: ok": no wrong byte, no lost connection, and the video always in time.
Speeds are only shown. The commands are described in main/cases.h and ../wifi/main/server.h.
"""
import pathlib
import socket
import sys
import time

import serial

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "eth"))
import measure as ethernet  # noqa: E402

wifi = ethernet.wifi

CASES_PORT = 5002
IDLE_SECONDS = 10
SECONDS = 20
LOG_DELAY_S = 0.3  # the measurement comes later over the serial port than the answer over Ethernet


class Cases(wifi.Commands):
    def __init__(self):
        self.socket = socket.create_connection((ethernet.BOARD_ADDRESS, CASES_PORT), wifi.TIMEOUT_S)
        self.lines = self.socket.makefile("r", encoding="ascii")


def run_case(cases, commands, stream, direction, seconds):
    """Without a direction, only the video."""
    print(f"\ncase: {direction or 'no data'}", flush=True)
    cases.send("START")
    cases.answer("GO")
    ok = True
    if direction:
        ok = ethernet.run(commands, stream, direction, seconds, slow_fails=False)
    else:
        time.sleep(seconds)
    cases.send("STOP")
    ok = cases.answer("DONE")[0] == "ok" and ok
    time.sleep(LOG_DELAY_S)
    return ok


def test(log, look):
    stream = wifi.Stream()
    log.wait_ready()
    commands = ethernet.connect()
    cases = Cases()
    if look:
        cases.send("SHAPES")
        cases.answer("GO")
    ok = run_case(cases, commands, stream, None, IDLE_SECONDS)
    for direction in wifi.DIRECTIONS:
        ok = run_case(cases, commands, stream, direction, SECONDS) and ok
        log.check()
    ethernet.close(commands)
    ethernet.close(cases)
    return ok


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[2:] not in ([], ["look"]):
        sys.exit(__doc__)
    with serial.Serial(sys.argv[1], wifi.BAUD, timeout=0.1) as port:
        wifi.reset(port)
        log = ethernet.Log(port)
        log.start()
        try:
            ok = test(log, "look" in sys.argv[2:])
            log.check()
        except (ethernet.Failure, OSError) as failure:
            print(f"FAILED: {failure}")
            ok = False
        log.stop()  # before the port closes under it
        print(f"RESULT: {'ok' if ok else 'failed'}", flush=True)
        return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
