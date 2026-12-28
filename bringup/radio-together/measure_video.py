"""Measure how much of its time the video uses while the Wi-Fi is busy, with bringup/radio-together
built with MODE=alone (or alone-..., which also tries the settings of tries/). Nobody is needed.

Usage: python measure_video.py <port> [long]
  long  5 minutes of receiving instead of the usual cases, for settings that look good.
Exit status: 0 on "RESULT: ok": no wrong byte, no lost connection, no buffer of the video over 90%
of its time while receiving and, with long, at least 2 MB/s.
The line SUMMARY has it all in one line: the speed in MB/s, the worst buffer, how many over 90%.
"""
import re
import sys
import time

import serial

import measure
from measure import wifi

USUAL = (("nothing", 20), ("receive", 20), ("receive", 20), ("send", 20), ("receive", 20))
LONG = (("receive", 60),) * 5
MIN_MB_PER_S = 2
VIDEO = re.compile(r"video: .*buffers: (\d+) late, (\d+) more over \d+%; worst .*?, ([\d.]+)% \(")


class Log(measure.Log):
    def __init__(self, port):
        super().__init__(port)
        self.video = None  # late, close, worst %

    def take(self, line):
        super().take(line)
        if found := VIDEO.match(line):
            self.video = int(found[1]), int(found[2]), float(found[3])


class Counter(wifi.Commands):
    """The server's commands, keeping how many bytes the last run moved."""

    def answer(self, start):
        words = super().answer(start)
        if start == "DONE":
            self.bytes = int(words[0]) + int(words[1])
        return words


def run_case(log, commands, cases, stream, direction, seconds):
    """Whether the data was right, MB/s, and the video's numbers."""
    print(f"\ncase: {direction}", flush=True)
    log.video = None
    cases.send("START idle quiet")
    cases.answer("GO")
    ok, speed = True, 0
    if direction == "nothing":
        time.sleep(seconds)
    else:
        start = time.monotonic()
        ok = wifi.transfer(log.address, commands, stream, direction, seconds, slow_fails=False)
        speed = commands.bytes / 1e6 / (time.monotonic() - start)
    cases.send("STOP")
    ok = cases.answer("DONE")[0] == "ok" and ok
    # The log comes over the cable and the answer over the network, so either may be first.
    deadline = time.monotonic() + 5
    while log.video is None and time.monotonic() < deadline:
        time.sleep(0.05)
    if log.video is None:
        raise wifi.Failure("no line about the video in the log")
    return ok, speed, *log.video


def test(log, long):
    stream = wifi.Stream()
    log.wait_ready()
    commands = Counter(log.address)
    cases = measure.Cases(log.address)
    ok = True
    summary = []
    speeds = []
    for direction, seconds in LONG if long else USUAL:
        right, speed, late, close, worst = run_case(log, commands, cases, stream, direction, seconds)
        summary.append(f"{direction} {speed:.2f} MB/s {worst:.1f}% {late + close} over")
        ok = right and ok
        if direction == "receive":
            speeds.append(speed)
            ok = late + close == 0 and ok
        log.check()
    cases.send("END")
    ok = cases.answer("DONE")[0] == "ok" and ok
    print("SUMMARY " + "; ".join(summary), flush=True)
    if log.lost:
        raise wifi.Failure(f"connections fell {log.lost} times")
    return ok and (not long or sum(speeds) / len(speeds) >= MIN_MB_PER_S)


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[2:] not in ([], ["long"]):
        sys.exit(__doc__)
    with serial.Serial(sys.argv[1], wifi.BAUD, timeout=0.1) as port:
        wifi.reset(port)
        log = Log(port)
        log.start()
        try:
            ok = test(log, len(sys.argv) == 3)
        except (wifi.Failure, OSError) as failure:
            print(f"FAILED: {failure}")
            ok = False
        log.stop()  # before the port closes under it
        print(f"RESULT: {'ok' if ok else 'failed'}", flush=True)
        return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
