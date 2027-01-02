#!/usr/bin/env python3
"""What the terminal says on a computer without a keyboard, over its last rows, with the real init, terminal and shell.
The emulator searches 3 s after the start, and soon pairs with its test keyboard by itself, so the notice shows only for
some seconds. How it is broken into rows: test/pc/notice-rows.c.

BUILD is the folder with the compiled emulator, PROGRAMS that of the programs. All else is temporary. With an argument
that ends in .png, only saves there a picture of the shell with the notice."""
import os
import pathlib
import shutil
import signal
import struct
import sys
import tempfile
import threading
import time
import traceback

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from pc_link import Emulator, TimeLimit  # noqa: E402

BUILD = pathlib.Path(os.environ.get("BUILD", "build/pc"))
PROGRAMS = pathlib.Path(os.environ.get("PROGRAMS", BUILD / "test/programs"))
SOON_S = 60  # only what never comes reaches it: see SOON_US in test.h
NOTICE = "No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer."
CONNECTED = "bluetooth: Keyboard connected."
PROMPT = "\u2665>"
WHITE, BLUE = 15, 4

failures = 0


def check(condition, what):
    global failures
    if not condition:
        failures += 1
        caller = sys._getframe(1)
        print(f"line {caller.f_lineno}, {threading.current_thread().name}: failed: {what}", flush=True)


class Screen:
    def __init__(self, computer):
        with computer.open_database("/dev/screen/settings") as settings:
            self.columns = settings["text_columns"]
            self.cursor_visible, self.shows = settings["text_cursor_visible"], settings["text_mode"]
        with computer.open_block("/dev/screen/text") as text:
            cells = list(struct.iter_unpack("<HBB", text.read()))
        self.rows = [cells[at:at + self.columns] for at in range(0, len(cells), self.columns)]

    def text(self, row):
        return "".join(chr(cell[0] or 32) for cell in self.rows[row]).rstrip()

    def notice(self):
        """Its rows, from the first one, and its text."""
        first = len(self.rows)
        while first > 0 and all(cell[1:] == (WHITE, BLUE) for cell in self.rows[first - 1]):
            first -= 1
        return self.rows[first:], " ".join(self.text(row).strip() for row in range(first, len(self.rows)))


def wait_screen(computer, condition, what):
    limit = time.monotonic() + SOON_S
    while not condition(screen := Screen(computer)):
        if time.monotonic() > limit:
            raise TimeLimit(f"{what}: the screen has {[screen.text(row) for row in range(len(screen.rows))]}")
        time.sleep(0.02)
    return screen


def start(tmp, *options):
    return Emulator.start(BUILD / "emulator", tmp / threading.current_thread().name, ["--no-net-clock", *options],
                          seconds=SOON_S)


def wait_notice(computer):
    return wait_screen(computer, lambda screen: screen.shows and screen.notice()[1] == NOTICE, "the notice")


def test_shell(tmp):
    """Below the prompt, until the keyboard comes."""
    with start(tmp, "--no-card", "--no-keyboard") as computer:
        screen = wait_notice(computer)
        rows = screen.notice()[0]
        check(all(row[0][0] == ord(" ") for row in rows), "a space at the left")
        wait_screen(computer, lambda screen: screen.cursor_visible and
                    PROMPT in "".join(map(screen.text, range(len(screen.rows)))), "the prompt and the cursor")
        computer.wait_log(CONNECTED, SOON_S)
        screen = wait_screen(computer, lambda screen: not screen.notice()[0], "the notice goes")
        check(not any(screen.text(row) for row in range(len(screen.rows) - len(rows), len(screen.rows))),
              "the rows are empty again")


def test_covered(tmp):
    """Over a full screen, whose text and cursor come back."""
    card = tmp / "covered-card"
    (card / "settings").mkdir(parents=True)
    (card / "settings/init").write_text("program = '/rom/bin/terminal /sd/inside r 200'\n")
    shutil.copy(PROGRAMS / "terminal-inside.prog", card / "inside")
    with start(tmp, "--card", card, "--no-keyboard") as computer:
        # The cursor changes right after the text shows. Below the lines are "reading" and an empty row.
        covered = wait_screen(computer, lambda screen: screen.notice()[1] == NOTICE and not screen.cursor_visible and
                              screen.text(0).startswith(f"{200 - (len(screen.rows) - 2):08d}"),
                              "the notice over all the lines and the cursor")
        count = len(covered.notice()[0])
        computer.wait_log(CONNECTED, SOON_S)
        after = wait_screen(computer, lambda screen: not screen.notice()[0] and screen.cursor_visible, "all is back")
        height = len(after.rows)
        check(covered.rows[:height - count] == after.rows[:height - count], "the rows above stayed")
        lines = [after.text(row) for row in range(height - count - 1, height)]
        wanted = [*(f"{i:08d} {i:054d}" for i in range(200 - count + 1, 200)), "reading", ""]
        check(lines[-len(wanted):] == wanted, f"what was covered: {lines}, not {wanted}")


def test_keyboard(tmp):
    """With one there is no notice. It would come 3 s after the start, and the state is "done" long before."""
    with start(tmp, "--no-card") as computer:
        wait_screen(computer, lambda screen: PROMPT in screen.text(0) + screen.text(1), "the prompt")
        with computer.open_database("/dev/bluetooth/first_keyboard") as first:
            limit = time.monotonic() + SOON_S
            while first["state"] != "done" and time.monotonic() < limit:
                time.sleep(0.02)
            check(first["state"] == "done" and "message" not in first.keys(), "no search, and no message")
        end = time.monotonic() + 5
        while time.monotonic() < end:
            check(not Screen(computer).notice()[0], "no notice")
            time.sleep(0.1)


TESTS = {"shell": test_shell, "covered": test_covered, "keyboard": test_keyboard}


def guard(test, tmp):
    global failures
    try:
        test(tmp)
    except Exception:
        failures += 1
        print(f"{threading.current_thread().name}: failed: {traceback.format_exc()}", flush=True)


def save_picture(path):
    with tempfile.TemporaryDirectory() as tmp, start(pathlib.Path(tmp), "--no-card", "--no-keyboard") as computer:
        wait_notice(computer)
        computer.screenshot().save(path)


def main():
    signal.signal(signal.SIGINT, signal.default_int_handler)  # run.sh starts all with it ignored
    if sys.argv[1:] and sys.argv[1].endswith(".png"):
        return save_picture(pathlib.Path(sys.argv[1]))
    with tempfile.TemporaryDirectory() as tmp:
        threads = [threading.Thread(target=guard, name=name, args=(test, pathlib.Path(tmp)))
                   for name, test in TESTS.items()]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
    print("RESULT: failed" if failures else "RESULT: ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
