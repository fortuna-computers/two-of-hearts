"""The program init, on both: it opens the shell, or what its setting says, and again when that ends. When nothing
works, a setting that can't be read, and a program that doesn't stop: test/pc/init.py.
Without a screen: test/kernel/init-program.c."""
import contextlib
import struct
import time

from pc_link import WRITE
from pc_link.user_test import check, on_board, program_file, soon

CHILD = "/tmp/child"
SETTINGS = "/settings/init"
PROMPT = "\u2665>"


def read_screen(computer):
    with computer.open_database("/dev/screen/settings") as settings:
        columns = settings["text_columns"]
    with computer.open_block("/dev/screen/text") as text:
        characters = "".join(chr(cell[0] or 32) for cell in struct.iter_unpack("<HBB", text.read()))
    return "\n".join(characters[at:at + columns].rstrip() for at in range(0, len(characters), columns)).rstrip("\n")


def wait_screen(computer, *texts, without=None):
    """Until all of these are on it, and the other isn't."""
    limit = time.monotonic() + soon()
    while any(text not in (screen := read_screen(computer)) for text in texts) or without and without in screen:
        check(time.monotonic() < limit, f"the screen has {screen!r}, and not {texts}")
        time.sleep(0.02)


def list_programs(computer):
    with computer.open_database("/proc") as programs:
        return set(filter(str.isdigit, programs.keys()))


@contextlib.contextmanager
def init(computer):
    """It runs meanwhile, on an empty screen. At the end nothing of it is left."""
    before = list_programs(computer)
    with computer.open_block("/dev/screen/text", WRITE) as text:
        text.write(0, bytes(text.size()))
    computer.run("init", "start")
    try:
        yield
    finally:
        said = computer.run("init", "stop")
    check(said == "", f"it stops by itself: {said}")
    left = list_programs(computer) - before
    check(not left, f"still running: {left}")
    with computer.open_database("/dev/screen/settings") as settings:
        check(not settings["text_mode"], "the text mode is off")


@contextlib.contextmanager
def setting(computer, program):
    """The card of the board is the user's: what was there comes back."""
    def change(value):
        with computer.open_database(SETTINGS, WRITE) as settings:
            if value is not None:
                settings["program"] = value
            elif "program" in settings.keys():
                del settings["program"]

    with computer.open_database(SETTINGS) as settings:
        before = settings["program"] if "program" in settings.keys() else None
    change(program)
    try:
        yield
    finally:
        change(before)


@on_board
def test_shell(computer):
    """Its folder, HOME and PATH, and a new one after `exit`. The home of the board is the user's: it is only looked
    at."""
    with setting(computer, None), init(computer):
        wait_screen(computer, f"/home {PROMPT}")
        computer.type("env HOME\n")
        wait_screen(computer, "env HOME\n/home\n")
        computer.type("env PATH\n")
        wait_screen(computer, "\n/rom/bin:/sd/bin\n")
        computer.type("exit\n")
        wait_screen(computer, f"/home {PROMPT}", without="env PATH")


@on_board
def test_background(computer):
    """What the shell left there ends with init."""
    computer.write_file(CHILD, program_file("shell-child"))
    with setting(computer, None), init(computer):
        wait_screen(computer, PROMPT)
        computer.type(f"{CHILD} wait &\n")
        wait_screen(computer, "waiting")


@on_board
def test_setting(computer):
    """Arguments, also a quoted one. It falls 3 times, and then the shell comes."""
    computer.write_file(CHILD, program_file("shell-child"))
    with setting(computer, f'/rom/bin/terminal {CHILD} arguments "two  words" b'), init(computer):
        wait_screen(computer, "<two  words><b>\n", "terminal ended 3 times in a row, right after it opened")
        wait_screen(computer, PROMPT)


@on_board
def test_crash(computer):
    """Each time init says so, and waits before the next one."""
    computer.write_file(CHILD, program_file("shell-child"))
    with setting(computer, f"{CHILD} crash"), init(computer):
        wait_screen(computer, "child crashed, the log says why")
        wait_screen(computer, PROMPT)
        said = sum("init: child crashed" in line for line in computer.log)
        check(said == 3, f"{said} times")


@on_board
def test_missing(computer):
    """Once is enough, and the shell comes."""
    with setting(computer, "/tmp/none a"), init(computer):
        wait_screen(computer, "/tmp/none: no such file or folder")
        wait_screen(computer, PROMPT)
