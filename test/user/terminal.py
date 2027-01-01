"""The program terminal, on both: what runs in it shows on the monitor and gets the keys. Its core, the codes and the
keys: test/pc/terminal.c. Without a screen: test/kernel/terminal.c."""
import contextlib
import struct
import time

from pc_link import WRITE, Ended
from pc_link.user_test import check, program_file, soon

TERMINAL = "/rom/bin/terminal"
INSIDE = "/tmp/inside"
CELL_BYTES = 4
GRAY, BLACK = 7, 0
PRINTED = 1 << 20  # bytes
LINE_BYTES = 64
FRAME_S = 0.016


class Screen:
    """The grid, as the monitor has it."""

    def __init__(self, computer):
        with computer.open_database("/dev/screen/settings") as settings:
            self.columns, self.row_count = settings["text_columns"], settings["text_rows"]
            self.cursor = settings["text_cursor_column"], settings["text_cursor_row"]
            self.cursor_visible, self.text_mode = settings["text_cursor_visible"], settings["text_mode"]
        with computer.open_block("/dev/screen/text") as text:
            self.cells = list(struct.iter_unpack("<HBB", text.read(0, CELL_BYTES * self.columns * self.row_count)))
        self.rows = ["".join(chr(cell[0]) for cell in self.cells[at:at + self.columns]).rstrip()
                     for at in range(0, len(self.cells), self.columns)]
        self.text = "\n".join(self.rows).rstrip("\n")


def wait_screen(computer, text, cursor=None):
    """Until the whole screen is this, with the cursor there. It moves right after the text shows."""
    limit = time.monotonic() + soon()
    while (screen := Screen(computer)).text != text or cursor and screen.cursor != cursor:
        check(time.monotonic() < limit, f"the screen has {screen.text!r} and the cursor {screen.cursor}, "
                                        f"not {text!r} and {cursor}")
        time.sleep(0.02)
    return screen


def wait_text(computer, text):
    """Until this is somewhere on it."""
    limit = time.monotonic() + soon()
    while text not in (screen := Screen(computer)).text:
        check(time.monotonic() < limit, f"the screen has {screen.text!r}, without {text!r}")
        time.sleep(0.02)
    return screen


@contextlib.contextmanager
def terminal(computer, *arguments):
    """Runs the program of the tests in it. What it leaves on the screen is removed."""
    computer.write_file(INSIDE, program_file("terminal-inside"))
    try:
        yield computer.start_program(TERMINAL, INSIDE, *arguments, pipes=("error",))
    finally:
        computer.change("screen.text_mode", "no")
        screen = Screen(computer)
        with computer.open_block("/dev/screen/text", WRITE) as text:
            text.write(0, struct.pack("<HBB", ord(" "), GRAY, BLACK) * len(screen.cells))


def check_end(program, result):
    end = program.wait(soon())
    check(end == Ended("finished", result), f"it ends with {result}: {end}")


def test_lines(computer):
    """The echo, Backspace, and Ctrl-D, which ends it."""
    with terminal(computer, "r") as program:
        screen = wait_screen(computer, "reading", (0, 1))
        check(screen.text_mode and screen.cursor_visible, "the text shows, and the cursor")
        computer.type("hekl")
        computer.press("BS")
        computer.press("BS")
        computer.type("llo é")
        wait_screen(computer, "reading\nhello é", (7, 1))
        computer.type("\nB\n")
        wait_screen(computer, "reading\nhello é\n<hello é>\nB\n<B>")
        computer.press("c+D")
        check_end(program, 0)
        screen = Screen(computer)
        check(screen.text == "reading\nhello é\n<hello é>\nB\n<B>" and screen.text_mode, "the text stays")


def test_colors(computer):
    """The 16 as they are, and the nearest of the others. What has more than 16 bits is a "?"."""
    codes = "\x1b[1;31;44ma\x1b[0;38;5;196mb\x1b[38;5;21mc\x1b[38;5;240md\x1b[0;48;5;231me\x1b[0m\U0001f600\x1b[?25l"
    with terminal(computer, "e", codes, "3") as program:
        check_end(program, 3)
        screen = Screen(computer)
        found = [(chr(character), ink, paper) for character, ink, paper in screen.cells[:6]]
        check(found == [("a", 9, 4), ("b", 1, 0), ("c", 4, 0), ("d", 8, 0), ("e", 7, 15), ("?", 7, 0)], f"{found}")
        check(not screen.cursor_visible, "the cursor is hidden")


def test_ctrl_c(computer):
    """It ends what is in the foreground, and not the terminal."""
    with terminal(computer, "f") as program:
        wait_screen(computer, "in front")
        computer.press("c+C")
        check_end(program, 0)
        text = Screen(computer).text
        check(text == "in front\n^C\nthe child was stopped", f"the screen: {text!r}")


def test_crash(computer):
    with terminal(computer, "c") as program:
        check_end(program, 1)
        screen = Screen(computer)
        check(screen.text == "before the crash\ninside crashed, the log says why", f"the screen: {screen.text!r}")
        check(screen.text_mode, "it still shows")


def test_stop(computer):
    """A program that does nothing about it, and one that ignores it, which is ended by force."""
    for letter, says, least in (("r", "reading", 0), ("i", "ignoring", 2)):
        with terminal(computer, letter) as program:
            wait_screen(computer, says)
            start = time.monotonic()
            program.ask_to_stop()
            check_end(program, 1)
            took = time.monotonic() - start
            check(least <= took < least + soon() / 2, f"{letter}: it took {took:.1f} s")
            text = Screen(computer).text
            check(text == f"{says}\ninside was stopped", f"the screen: {text!r}")


def test_cannot_start(computer):
    """The reason is in its error and in the log, and the screen stays as it was."""
    computer.write_file("/tmp/text", b"just text")
    for path, said in (("/tmp/none", "/tmp/none: no such file or folder"), ("tmp/text", "/tmp/text: not a program")):
        program = computer.start_program(TERMINAL, path, pipes=("error",))
        end = program.wait(soon())
        check(end.how == "finished" and end.result > 2, f"the error is the result: {end}")
        text = program.error.read(seconds=soon()).decode()
        check(text.startswith(f"terminal: {said}"), f"its error: {text!r}")
        computer.wait_log(text.removeprefix("terminal: ").rstrip(), soon())
    program = computer.start_program(TERMINAL, pipes=("error",))
    check_end(program, 2)
    check(not Screen(computer).text_mode, "the text mode is off")


def test_left_running(computer):
    """What the program left there, which never stops writing, doesn't keep the terminal."""
    with terminal(computer, "l") as program:
        check_end(program, 3)


def test_size(computer):
    """The program hears of another one."""
    with computer.open_database("/dev/screen/settings") as settings:
        first = settings["width"], settings["height"]
    other = (800, 600) if first != (800, 600) else (848, 480)
    try:
        with terminal(computer, "s"):
            sizes = []
            for size in (None, other, first):
                if size:
                    with computer.open_database("/dev/screen/settings", WRITE) as settings:
                        settings["width"], settings["height"] = size
                screen = Screen(computer)
                sizes.append(f"{screen.columns}x{screen.row_count}")
                wait_screen(computer, "xterm-256color\n" + "\n\n".join(sizes), (0, 2 * len(sizes)))
    finally:
        with computer.open_database("/dev/screen/settings", WRITE) as settings:
            settings["width"], settings["height"] = first


def test_fast_output(computer):
    """The last lines are right, and it drew at most 60 times per second."""
    count = PRINTED // LINE_BYTES
    before, start = int(computer.value("screen.flushes").text), time.monotonic()
    with terminal(computer, "p", str(count)) as program:
        end = program.wait(soon() * 3)
        took = time.monotonic() - start
        check(end == Ended("finished", 0), f"its end: {end}")
        flushes = int(computer.value("screen.flushes").text) - before
        screen = Screen(computer)
        lines = [f"{i:08} {i:054}" for i in range(count - screen.row_count + 2, count)] + ["the last one"]
        check(screen.rows == lines + [""], f"the last lines: {screen.text!r}")
        check(screen.cursor == (0, screen.row_count - 1), f"the cursor: {screen.cursor}")
        check(2 < flushes <= took / FRAME_S + 3, f"it drew {flushes} times in {took:.2f} s")


def test_keys_while_it_prints(computer):
    with terminal(computer, "k") as program:
        wait_text(computer, "0000")
        computer.type("q")
        check_end(program, 0)
        last = Screen(computer).text.splitlines()[-1]
        check(last == "the key came", f"the last line: {last!r}")
