"""Check that no key of a Bluetooth keyboard gets lost or repeated while the Nano's Wi-Fi is busy, with
bringup/radio-together and the C6's trial firmware (main/share.h).

Usage: python measure_typing.py <port> [mode]
  mode  how the C6 shares its radio, 3 (no slices) without it.
To be run by who types, in a terminal: it shows what the board got, letter by letter. Connect the
keyboard when a STEP line asks, and at "TYPE NOW" type SENTENCE, then Enter, LINES times, without
correcting mistakes. The Wi-Fi sends and receives in turns until the last line. Everything else that
is said meanwhile goes to LOG_FILE.
Exit status: 0 on "RESULT: ok": every line as it should be, and what measure_share.py asks for.
"""
import contextlib
import pathlib
import sys
import time

import serial

import measure
from measure import wifi
from measure_keyboard import measured

SENTENCE = "the quick brown fox jumps over the lazy dog"
LINES = 10
SECONDS = 5  # of each transfer
LIMIT_S = 300  # for all the typing
LOG_FILE = pathlib.Path(__file__).parent / "build" / "typing.log"
ENTER, SPACE, LETTER_A = 40, 44, 4  # USB's numbers of the keys


def letter(key):
    if key == SPACE:
        return " "
    return chr(ord("a") + key - LETTER_A) if LETTER_A <= key < LETTER_A + 26 else f"<{key}>"


class Log(measure.Log):
    def __init__(self, port):
        super().__init__(port)
        self.lines = [""]  # typed; the last isn't finished
        self.screen = None  # where to show them

    def show(self, text):
        if self.screen:
            print(text, end="", file=self.screen, flush=True)

    def take(self, line):
        super().take(line)
        if line.startswith("KEY "):
            key = int(line.split()[1])
            if key == ENTER:
                self.lines.append("")
                self.show(f"\n{len(self.lines)}: " if len(self.lines) <= LINES else "\nenough, wait\n")
            else:
                self.lines[-1] += letter(key)
                self.show(letter(key))


def test(log, mode):
    stream = wifi.Stream()
    log.wait_ready()
    commands = wifi.Commands(log.address)
    cases = measure.Cases(log.address)
    for command in ("KEYBOARD on 0 0", f"SHARE {mode}"):
        cases.send(command)
        cases.answer("GO")

    def transfers():
        log.lines = [""]
        log.screen = screen
        log.show(f"\nTYPE NOW, {LINES} times, each with Enter:\n   {SENTENCE}\n1: ")
        end = time.monotonic() + LIMIT_S
        ok = True
        while len(log.lines) <= LINES and time.monotonic() < end:
            for direction in ("send", "receive"):
                ok = wifi.transfer(log.address, commands, stream, direction, SECONDS,
                                   slow_fails=False) and ok
        return ok

    screen = sys.stdout
    with open(LOG_FILE, "w") as file, contextlib.redirect_stdout(file):
        ok = measured(cases, transfers)
    log.screen = None
    log.check()
    cases.send("END")
    ok = cases.answer("DONE")[0] == "ok" and ok
    typed = log.lines[:-1]
    for line in typed:
        print(f"{'right' if line == SENTENCE else 'WRONG'}: {line}")
    if log.lost:
        raise wifi.Failure(f"connections fell {log.lost} times")
    if len(typed) < LINES:
        raise wifi.Failure(f"only {len(typed)} of {LINES} lines")
    return ok and all(line == SENTENCE for line in typed)


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    mode = int(sys.argv[2]) if len(sys.argv) == 3 else 3
    with serial.Serial(sys.argv[1], wifi.BAUD, timeout=0.1) as port:
        wifi.reset(port)
        log = Log(port)
        log.start()
        try:
            ok = test(log, mode)
        except (wifi.Failure, OSError) as failure:
            print(f"FAILED: {failure}")
            ok = False
        log.stop()  # before the port closes under it
        print(f"RESULT: {'ok' if ok else 'failed'}", flush=True)
        return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
