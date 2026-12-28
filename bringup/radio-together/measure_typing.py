"""Check that no key of a Bluetooth keyboard gets lost or repeated while the Nano's Wi-Fi is busy, with
bringup/radio-together and the C6's trial firmware (main/share.h).

Usage: python measure_typing.py <port> [mode]
  mode  how the C6 shares its radio, 3 (no slices) without it.
Someone connects the keyboard when a STEP line asks, and at "TYPE NOW" types SENTENCE, then Enter,
LINES times, without correcting mistakes. The Wi-Fi sends and receives in turns until the last line.
Exit status: 0 on "RESULT: ok": every line as it should be, and what measure_share.py asks for.
"""
import sys
import time

import serial

import measure
from measure import wifi
from measure_keyboard import measured

SENTENCE = "the quick brown fox jumps over the lazy dog"
LINES = 8
SECONDS = 5  # of each transfer
LIMIT_S = 300  # for all the typing
ENTER, SPACE, LETTER_A = 40, 44, 4  # USB's numbers of the keys


def letter(key):
    if key == SPACE:
        return " "
    return chr(ord("a") + key - LETTER_A) if LETTER_A <= key < LETTER_A + 26 else f"<{key}>"


class Log(measure.Log):
    def __init__(self, port):
        super().__init__(port)
        self.lines = [""]  # typed; the last isn't finished

    def take(self, line):
        super().take(line)
        if line.startswith("KEY "):
            key = int(line.split()[1])
            if key == ENTER:
                self.lines.append("")
            else:
                self.lines[-1] += letter(key)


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
        print(f"TYPE NOW, {LINES} times, each with Enter: {SENTENCE}", flush=True)
        end = time.monotonic() + LIMIT_S
        ok = True
        while len(log.lines) <= LINES and time.monotonic() < end:
            for direction in ("send", "receive"):
                ok = wifi.transfer(log.address, commands, stream, direction, SECONDS,
                                   slow_fails=False) and ok
        return ok

    ok = measured(cases, transfers)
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
