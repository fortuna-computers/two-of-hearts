"""Reset the board and copy its log to the terminal until the test's RESULT line.

Usage: python log.py <port> [seconds]
Exit status: 0 on "RESULT: ok"; 1 on another result, a crash or a timeout.
Runs with ESP-IDF's Python, which has pyserial.
"""
import sys
import time

import serial

BAUD = 115200
CRASHES = ("Guru Meditation", "abort() was called", "assert failed", "Stack smashing")


def verdict(line):
    """True or False when the line settles the test, None otherwise."""
    if "RESULT:" in line:
        return line.split("RESULT:", 1)[1].strip() == "ok"
    if any(crash in line for crash in CRASHES):
        return False
    return None


def reset(port):
    # RTS alone holds the chip in reset; with DTR off it then starts the firmware
    # from flash instead of entering download mode.
    port.dtr = False
    port.rts = True
    time.sleep(0.1)
    port.reset_input_buffer()
    port.rts = False


def watch(port, seconds):
    deadline = time.monotonic() + seconds
    pending = b""
    while time.monotonic() < deadline:
        pending += port.read(port.in_waiting or 1)
        *lines, pending = pending.split(b"\n")
        for raw in lines:
            line = raw.decode("utf-8", "replace").rstrip("\r")
            print(line, flush=True)
            result = verdict(line)
            if result is not None:
                return result
    print(f"log.py: no RESULT line within {seconds:g} s", file=sys.stderr)
    return False


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    seconds = float(sys.argv[2]) if len(sys.argv) == 3 else 15
    with serial.Serial(sys.argv[1], BAUD, timeout=0.1) as port:
        reset(port)
        return 0 if watch(port, seconds) else 1


if __name__ == "__main__":
    sys.exit(main())
