"""The Nano's log and tests, from the PC. Runs with ESP-IDF's Python, which has pyserial.

Usage: python nano.py [--port PORT] log
       python nano.py [--port PORT] test [NAME...]
  log   resets the board and shows its log until Ctrl-C
  test  runs the tests of test/nano/tests.txt whose names start with a NAME, or all of them;
        flashes them first if the board has something else

`make nano-log` and `make nano-test` call it. Description: doc/internals/nano.md
"""
import argparse
import hashlib
import pathlib
import re
import subprocess
import sys
import time

import serial

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "bringup"))
from log import CRASHES, reset  # noqa: E402

BAUD = 3000000
TESTS = ROOT / "test/nano/tests.txt"
TESTS_BUILD = ROOT / "build/nano/tests"
TESTS_ELF = TESTS_BUILD / "two-of-hearts-tests.elf"

START_S = 5  # from the reset until the board is ready
TEST_S = 30
BATTERY_S = 300  # Andre's limit for all the tests, resets included


class Failure(Exception):
    """Something that ends the script, not only one test."""


class Test:
    def __init__(self, line):
        self.name, self.file, *mark = line.split(None, 2)
        self.mark = mark[0].strip() if mark else ""
        if self.mark not in ("", "fresh", "skip"):
            raise Failure(f"{TESTS}: {self.name}: unknown mark: {self.mark}")


class Board:
    def __init__(self, port):
        self.port = serial.Serial(port, BAUD, timeout=0.05)
        self.pending = b""

    def close(self):
        self.port.close()

    def reset(self):
        self.pending = b""
        reset(self.port)

    def line(self, deadline):
        """The next line, or None when the time runs out."""
        while b"\n" not in self.pending:
            if time.monotonic() >= deadline:
                return None
            self.pending += self.port.read(self.port.in_waiting or 1)
        raw, self.pending = self.pending.split(b"\n", 1)
        # The ROM's own lines come at another speed, as noise before our first one.
        return re.sub(r"^[^ -~]+", "", raw.decode("ascii", "replace").rstrip("\r"))

    def ready(self, seconds=START_S):
        """The hash of the program that says it is ready for a test, or None."""
        deadline = time.monotonic() + seconds
        while (line := self.line(deadline)) is not None:
            if found := re.search(r"READY ([0-9a-f]+)$", line):
                return found[1]
        return None

    def send(self, line):
        self.port.write(line.encode() + b"\n")


def show_log(port):
    board = Board(port)
    board.reset()
    try:
        while True:
            if (line := board.line(time.monotonic() + 1)) is not None:
                print(line, flush=True)
    except KeyboardInterrupt:
        print()


def choose_tests(names):
    lines = TESTS.read_text().splitlines()
    tests = [Test(line) for line in lines if line.strip() and not line.startswith("#")]
    for name in names:
        if not any(test.name.startswith(name) for test in tests):
            raise Failure(f"no test starts with {name}; they are in {TESTS}")
    return [test for test in tests if test.mark != "skip"
            and (not names or test.name.startswith(tuple(names)))]


def flash(port):
    print("flashing the tests", flush=True)
    command = [sys.executable, "-m", "esptool", "--chip", "esp32p4", "--port", port, "--baud", str(BAUD),
               "--before", "default-reset", "--after", "hard-reset", "write-flash", "@flash_args"]
    done = subprocess.run(command, cwd=TESTS_BUILD, capture_output=True, text=True)
    if done.returncode != 0:
        raise Failure(f"flashing failed:\n{done.stdout}{done.stderr}")


def open_board(port):
    """The board, just reset, with the tests that were built."""
    wanted = hashlib.sha256(TESTS_ELF.read_bytes()).hexdigest()
    for flashed in (False, True):
        if flashed:
            flash(port)
        board = Board(port)
        board.reset()
        found = board.ready()
        if found and wanted.startswith(found):
            return board
        board.close()
    raise Failure(f"the board doesn't get ready, even after flashing (it said: {found})")


def restart(board):
    board.reset()
    if not board.ready():
        raise Failure("the board doesn't get ready after a reset")


def run_test(board, test, end):
    """Returns why it failed, or None, and what the board wrote. A board that is ready for another
    test has said so."""
    output = []
    deadline = min(time.monotonic() + TEST_S, end)
    board.send(test.name)
    while (line := board.line(deadline)) is not None:
        output.append(line)
        if line == "RESULT: ok":
            return None, output
        if line == "RESULT: failed":
            return "failed", output
        if "CRASH: " in line or any(crash in line for crash in CRASHES):
            while (line := board.line(time.monotonic() + 0.5)) is not None and len(output) < 100:
                output.append(line)
            return "crashed", output
        if line.startswith("UNKNOWN "):
            return "the board doesn't know it", output
        if "READY " in line:
            return "the board restarted", output
    return "no result in time", output


def run_tests(port, names):
    tests = choose_tests(names)
    board = open_board(port)
    fresh = True  # no test has run since the reset
    failed = 0
    start = time.monotonic()
    end = start + BATTERY_S
    left = list(tests)
    while left and time.monotonic() < end:
        test = left.pop(0)
        test_start = time.monotonic()
        if test.mark == "fresh" and not fresh:
            restart(board)
        problem, output = run_test(board, test, end)
        fresh = False
        # After a RESULT line, the board gets ready by itself.
        clean = problem in (None, "failed") and board.ready()
        if problem is None and not clean:
            problem = "the board didn't get ready again"
        seconds = time.monotonic() - test_start
        if problem:
            failed += 1
            print(f"FAILED  {test.name} ({problem}, {seconds:.1f} s)")
            for line in output:
                print(f"        {line}")
        else:
            print(f"ok      {test.name} ({seconds:.1f} s)")
        sys.stdout.flush()
        if not clean and left:
            restart(board)
            fresh = True
    board.close()

    total = time.monotonic() - start
    if left:
        print(f"stopped after {total:.0f} s, the limit; not run: {' '.join(t.name for t in left)}")
    if failed:
        print(f"{failed} of {len(tests)} failed, {total:.0f} s")
    elif not left:
        print(f"all {len(tests)} passed, {total:.0f} s")
    return not failed and not left


def main():
    parser = argparse.ArgumentParser(description="The Nano's log and tests, from the PC.")
    parser.add_argument("--port", default="/dev/ttyACM0")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("log", help="reset the board and show its log until Ctrl-C")
    commands.add_parser("test", help="run the tests").add_argument("names", nargs="*", metavar="NAME")
    options = parser.parse_args()
    try:
        if options.command == "log":
            show_log(options.port)
            return 0
        return 0 if run_tests(options.port, options.names) else 1
    except (Failure, serial.SerialException) as e:
        print(f"nano.py: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
