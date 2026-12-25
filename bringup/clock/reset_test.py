"""Does the P4's RTC counter keep counting while its reset line (EN) is low? With bringup/clock.

Usage: python reset_test.py <port>
Exit status: 0 on "RESULT: ok": the answer can be trusted, not that the time survives.
Runs with ESP-IDF's Python, which has pyserial. No cell may be on the battery connector.
"""
import pathlib
import sys
import time

import serial

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))
from log import BAUD, reset, verdict  # noqa: E402

CRYSTAL_HZ = 32768
MAX_PPM = 200
MARKER = 0x2A0C10C5  # the same in main.c
ROUNDS = 3
LOW_S = 5
TOLERANCE_S = 1
# How long the board runs after its BOOT line before the counter is read. A counter that restarts
# then always comes back lower than it was, since every start takes about the same time.
RUN_S = 2
ANSWER_S = 10
MODES = {"a": "automatic switch", "v": "main power only"}


class Failure(Exception):
    pass


def wait_line(port, start, seconds):
    """The first line that begins with start and when it came. Prints everything on the way."""
    deadline = time.monotonic() + seconds
    pending = b""
    while time.monotonic() < deadline:
        pending += port.read(1)
        if not pending.endswith(b"\n"):
            continue
        now = time.monotonic()
        line = pending.decode("utf-8", "replace").rstrip()
        pending = b""
        print(f"  | {line}", flush=True)
        if line.startswith(start):
            return line, now
        if line.startswith("FAILED") or verdict(line) is False:
            raise Failure("the board failed")
    raise Failure(f"no {start} from the board within {seconds} s")


def fields(line):
    return dict(item.split("=") for item in line.split()[1:])


def wait_boot(port):
    line, when = wait_line(port, "BOOT", ANSWER_S)
    boot = fields(line)
    if boot["source"] != "xtal32k":
        raise Failure("the clock isn't running from the crystal")
    return int(boot["counter"]), int(boot["store"], 16), int(boot["reason"]), when


def command(port, letter, answer, seconds=ANSWER_S):
    port.write(letter.encode())
    return wait_line(port, answer, seconds)


def hold_reset(port):
    port.dtr = False
    port.rts = True
    time.sleep(LOW_S)
    port.reset_input_buffer()
    port.rts = False


def restart(port):
    port.write(b"s")


def compare(before, after, elapsed):
    """One word for what the counter did, and its advance in seconds."""
    advance = (after - before) / CRYSTAL_HZ
    if advance < 0:
        return "restarted", advance
    if abs(advance - elapsed) <= TOLERANCE_S:
        return "kept", advance
    if abs(advance - (elapsed - LOW_S)) <= TOLERANCE_S:
        return "paused", advance
    return "unclear", advance


def run_round(port, mode, do_reset):
    """Returns the word and whether the marker was still there."""
    time.sleep(RUN_S)
    command(port, mode, "MODE")
    command(port, "m", "STORE")
    line, read_at = command(port, "c", "COUNTER")
    before = int(line.split()[1])
    do_reset(port)
    after, store, reason, booted_at = wait_boot(port)
    elapsed = booted_at - read_at
    word, advance = compare(before, after, elapsed)
    marked = store == MARKER
    print(f"{word}: {elapsed:.2f} s on the PC, {advance:.2f} s on the counter, "
          f"marker {'kept' if marked else f'lost ({store:08x})'}, reset reason {reason}",
          flush=True)
    return word, marked


def check_crystal(port):
    line, _ = command(port, "f", "FREQUENCY", 15)
    ppm = float(fields(line)["ppm"])
    if abs(ppm) > MAX_PPM:
        raise Failure(f"the crystal is off by {ppm} ppm, more than {MAX_PPM}")


def test(port):
    reset(port)
    wait_boot(port)
    check_crystal(port)

    print("Control: a restart by software")
    if run_round(port, "a", restart) != ("kept", True):
        raise Failure("the control: a software restart must keep the counter and the marker")

    trusted = True
    answers = []
    for mode, name in MODES.items():
        words = []
        for number in range(1, ROUNDS + 1):
            print(f"{name}, round {number}: the reset line low for {LOW_S} s")
            words.append(run_round(port, mode, hold_reset)[0])
        agreed = len(set(words)) == 1 and words[0] != "unclear"
        trusted = trusted and agreed
        answers.append(f"ANSWER: {words[0] if agreed else 'rounds differ or are unclear'} ({name})")
    print("\n".join(answers))
    return trusted


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with serial.Serial(sys.argv[1], BAUD, timeout=0.1) as port:
        try:
            ok = test(port)
        except Failure as failure:
            print(f"FAILED: {failure}")
            ok = False
    print(f"RESULT: {'ok' if ok else 'failed'}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
