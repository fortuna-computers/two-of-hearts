"""The shell's `edit` and `more`, on both, in a pty, where the test is the terminal. What their keys do to a text:
test/kshell/editor.c and less.c."""
import contextlib
import importlib.util
import time
from pathlib import Path

from pc_link import Ended, Refused
from pc_link.user_test import check, on_board, soon

spec = importlib.util.spec_from_file_location("shell_tests", Path(__file__).with_name("shell.py"))
shell = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shell)

PROMPT = shell.PROMPT
ROWS = 24
MB = 1 << 20
SAVE, LEAVE, SEARCH = "\x13", "\x11", "\x06"
ENTER_SCREEN, LEAVE_SCREEN = "\x1b[?1049h", "\x1b[?1049l"


def check_file(computer, path, data):
    found = computer.read_file(path)
    check(found == data, f"{path}: {len(found)} bytes, {found[:80]!r}, not {len(data)}, {data[:80]!r}")


def wait_last_row(t, text):
    """Until the last row begins with this: what the editor says, and where the cursor is."""
    t._wait(lambda: t.screen.rows[-1].startswith(text), lambda: f"the last row {text!r}")


def begin(t, line):
    t.type(f"{line}\r")
    t.wait(ENTER_SCREEN)


def leave(t, key):
    """Back at the prompt, with the screen as it was."""
    t.type(key)
    t.wait(LEAVE_SCREEN)
    t.wait(shell.BACK)
    t.wait_line("")
    t.check_settings(lines=False)


def refuse(t, line, error):
    t.type(f"{line}\r")
    t.wait(f"{error}\r\n")
    t.wait("result 1\r\n")
    t.wait_line("")


# ---- edit ----

@on_board
def test_edit(computer):
    with shell.terminal(computer) as t:
        begin(t, "edit new")
        wait_last_row(t, "new file")
        t.type("one\rtwo é\r\x03")  # Ctrl-C is a key, without use
        wait_last_row(t, "new * 3:1 of 3  Ctrl-S save, Ctrl-Q leave")
        t.wait_screen("one", "two é", *[""] * (ROWS - 3), t.screen.rows[-1])
        check(all(entry.name != "new" for entry in computer.list("/tmp")), "not saved yet")
        t.type(SAVE)
        wait_last_row(t, "saved, 11 bytes")
        check_file(computer, "/tmp/new", "one\ntwo é\n".encode())
        leave(t, LEAVE)
        t.wait_screen(shell.HELP, PROMPT + "edit new", PROMPT)
        begin(t, "edit new")
        wait_last_row(t, "new 1:1 of 3")
        t.type(SEARCH + "two\r")
        wait_last_row(t, "new 2:1 of 3")
        t.type("x" + LEAVE)
        wait_last_row(t, "Leave without saving? y or n")
        t.type("n")
        wait_last_row(t, "new * 2:2 of 3")
        t.type(LEAVE)
        wait_last_row(t, "Leave without saving? y or n")
        leave(t, "y")
        t.type("cat new\r")
        t.wait("one\r\ntwo é\r\n")
        t.wait_line("")
        t.type("edit new\rz")  # typed before the editor is there, or after
        t.wait(ENTER_SCREEN)
        t.type(SAVE)
        wait_last_row(t, "saved, ")
        leave(t, LEAVE)
    check_file(computer, "/tmp/new", "zone\ntwo é\n".encode())


@on_board
def test_edit_refuses(computer):
    computer.make_folder("/tmp/d")
    computer.write_file("/tmp/bytes", b"a\x00b")
    with shell.terminal(computer) as t:
        refuse(t, "edit d", "edit: d: a folder")
        refuse(t, "edit bytes", "edit: bytes: not text")
        refuse(t, "edit none/a", "edit: none/a: no such file or folder")
        refuse(t, "edit /dev/log", "edit: /dev/log: edit is for files and databases")
        refuse(t, "edit /dev/screen/text", "edit: /dev/screen/text: edit is for files and databases")
        refuse(t, "echo a | edit a", "edit needs a terminal")
        refuse(t, "edit a > b", "edit needs a terminal")
        t.type("edit\r")
        t.wait("usage: edit PATH\r\n")
    shell.run(computer, "edit a", "", "edit needs a terminal\nresult 1\n", 1)


@on_board
def test_large(computer):
    """1 MB is the most for both. One test, since the file takes seconds to get to the board."""
    text = b"0123456789abcde\n" * (MB // 16)
    computer.write_file("/tmp/large", text)
    with shell.terminal(computer) as t:
        begin(t, "edit large")
        wait_last_row(t, "large 1:1 of 65537")
        t.type("x")
        wait_last_row(t, "no more fits")
        t.type("\x1b[3~y" + SAVE)
        wait_last_row(t, "saved, 1,048,576 bytes")
        leave(t, LEAVE)
        with computer.open_block("/tmp/large") as block:
            check(block.read(0, 20) == b"y123456789abcde\n0123", "what was saved")
        begin(t, "more large")
        t.type("\x1b[F")
        wait_last_row(t, "65514-65536 of 65536 ")  # all of it
        leave(t, "q")
        t.type("write large more\r")
        t.wait("5 bytes written\r\n")
        t.wait_line("")
        refuse(t, "edit large", "edit: large: over 1 MB, too long for edit")
        begin(t, "more large")
        t.wait("y123456789abcde")
        t.type("\x1b[F")
        t._wait(lambda: t.screen.rows[-2] == "(the rest didn't fit in 1 MB)", lambda: "the last line")
        leave(t, "q")


@on_board
def test_edit_read_only(computer):
    computer.write_file("/tmp/fixed", b"fixed\n")
    with computer.open_database("/tmp", shell.WRITE) as folder:
        folder["fixed/read_only"] = True
    try:
        with shell.terminal(computer) as t:
            begin(t, "edit fixed")
            wait_last_row(t, "fixed 1:1 of 2")
            t.type("x")
            wait_last_row(t, "read only")
            leave(t, LEAVE)
    finally:
        with computer.open_database("/tmp", shell.WRITE) as folder:
            folder["fixed/read_only"] = False
    check_file(computer, "/tmp/fixed", b"fixed\n")


@on_board
def test_edit_full(computer):
    """Without room the save fails, the old text is whole, and the new one is still in the editor."""
    computer.write_file("/tmp/full", b"old\n")
    before = computer.value("ramdisk.keep_free").text
    with shell.terminal(computer) as t:
        begin(t, "edit full")
        for i in range(1, 11):  # the pty holds 4,096 bytes
            t.type("more\r" * 200)
            wait_last_row(t, f"full * {200 * i + 1}:1 of ")
        try:
            computer.change("ramdisk.keep_free", "1000000000")
            t.type(SAVE)
            wait_last_row(t, "not saved: ")
            check_file(computer, "/tmp/full", b"old\n")
        finally:
            computer.change("ramdisk.keep_free", before)
        t.type(SAVE)
        wait_last_row(t, "saved, 10,004 bytes")
        leave(t, LEAVE)
    check_file(computer, "/tmp/full", b"more\n" * 2000 + b"old\n")


@on_board
def test_edit_database(computer):
    """A file that nobody has open as a database takes any text. One that a program has open, only what is valid."""
    computer.write_file("/tmp/a.toml", b"a = 1\n")
    computer.write_file("/tmp/b.json", b'{"b": 1}\n')
    with shell.terminal(computer) as t:
        begin(t, "edit a.toml")
        t.type("x\r" + SAVE)
        wait_last_row(t, "saved, but line 1 isn't valid TOML")
        check_file(computer, "/tmp/a.toml", b"x\na = 1\n")
        t.type("\x1b[3~" * 2 + SAVE)
        wait_last_row(t, "saved, 6 bytes")
        leave(t, LEAVE)
        begin(t, "edit b.json")
        t.type("x" + SAVE)
        wait_last_row(t, "saved, but line 1 isn't valid JSON")
        leave(t, LEAVE)
        with computer.open_database("/tmp/a.toml", shell.WRITE) as held:
            begin(t, "edit a.toml")
            wait_last_row(t, "a.toml 1:1 of 2")
            t.type("x\r" + SAVE)
            wait_last_row(t, "not saved: line 1 isn't valid TOML")
            check(held["a"] == 1, "the old value")
            t.type("\x1b[3~" * 2 + "\x1b[F\x7f2" + SAVE)
            wait_last_row(t, "saved, 6 bytes")
            check(held["a"] == 2, "the new value")
            leave(t, LEAVE)


@on_board
def test_edit_module(computer):
    """The values of a module, as TOML."""
    with shell.terminal(computer) as t:
        path = f"{t.path}/settings"
        begin(t, f"edit {path}")
        wait_last_row(t, "settings 1:1 of ")
        t.type(SEARCH + "newlines = \r" + "\x1b[F" + "\x7f" * 4 + "x" + SAVE)
        wait_last_row(t, "not saved: line ")
        t.type(LEAVE)
        wait_last_row(t, "Leave without saving? y or n")
        leave(t, "y")
        refuse(t, f"edit /proc/{computer.own_number()}", f"edit: /proc/{computer.own_number()}: a folder")


@on_board
def test_edit_new_size(computer):
    computer.write_file("/tmp/wide", b"0123456789" * 7 + b"\nsecond\n")
    with shell.terminal(computer) as t:
        begin(t, "edit wide")
        wait_last_row(t, "wide 1:1 of 3")
        t.resize(40, 10)
        t._wait(lambda: len(t.screen.rows) == 10 and t.screen.rows[-1].startswith("wide 1:1 of 3") and
                t.screen.rows[0] == "0123456789" * 3 + "012345678>", lambda: "the smaller screen")
        t.resize(80, 24)
        wait_last_row(t, "wide 1:1 of 3")
        leave(t, LEAVE)


@on_board
def test_edit_stop(computer):
    """It ends at once, and what isn't saved is lost."""
    computer.write_file("/tmp/kept", b"kept\n")
    with shell.terminal(computer) as t:
        begin(t, "edit kept")
        number, = t.wait_front(1)
        t.type("x")
        wait_last_row(t, "kept * 1:2 of 2")
        computer.start_program(shell.SHELL, "-c", f"kill {number}", folder="/tmp").wait(soon())
        t.wait(LEAVE_SCREEN)
        t.wait("result 1\r\n")
        t.wait_line("")
        t.check_settings(lines=False)
    check_file(computer, "/tmp/kept", b"kept\n")


# ---- more ----

def lines(first, last):
    return [f"line {i}" for i in range(first, last + 1)]


def status(first, last, total, more=""):
    return f"{first}-{last} of {total}{more}  arrows, Page Up/Down, Home, End, / search, n next, q quit"[:79]


def wait_page(t, first, total, more=""):
    last = first + ROWS - 2
    t.wait_screen(*lines(first, last), status(first, last, total, more))


@on_board
def test_more(computer):
    computer.write_file("/tmp/lines", "".join(f"{line}\n" for line in lines(1, 1000)).encode())
    with shell.terminal(computer) as t:
        begin(t, "more lines")
        wait_page(t, 1, 1000)
        for keys, first in (("\x1b[B", 2), ("\x1b[6~", 25), ("\x1b[A", 24), ("\x1b[5~", 1), ("\x1b[F", 978),
                            ("\x1b[H", 1), ("/line 50\r", 50), ("n", 500), ("x\x01", 500)):
            t.type(keys)
            wait_page(t, first, 1000)
        t.type("/none\r")
        wait_page(t, 500, 1000, ", not found")
        leave(t, "q")
        t.wait_screen(shell.HELP, PROMPT + "more lines", PROMPT)
        begin(t, "cat lines | more")
        wait_page(t, 1, 1000)
        leave(t, "\x1b")
        begin(t, "more < lines")
        wait_page(t, 1, 1000)
        t.resize(40, 10)
        t.wait_screen(*lines(1, 9), status(1, 9, 1000)[:39])
        t.resize(80, 24)
        wait_page(t, 1, 1000)
        t.type("\x03")
        t.wait(LEAVE_SCREEN)
        t.wait_line("")
        t.check_settings(lines=False)


@on_board
def test_more_short(computer):
    """What fits stays on the screen, as the output of any command."""
    computer.make_folder("/tmp/d")
    for name in ("a", "b"):
        computer.write_file(f"/tmp/d/{name}", b"")
    computer.write_file("/tmp/odd", b"\ta\r\n\x1bb\xff")
    with shell.terminal(computer) as t:
        t.type("ls d | more\r")
        t.wait_screen(shell.HELP, PROMPT + "ls d | more", "a", "b", PROMPT)
        t.type("\x0cmore odd d/a\r")
        t.wait("usage: more [PATH]\r\n")
        t.type("\x0cmore odd\r")
        t.wait_screen(PROMPT + "more odd", "        a", "?b?", PROMPT)
        t.type("\x0cmore d/a\r")
        t.wait_screen(PROMPT + "more d/a", "empty", PROMPT)
        refuse(t, "more d", "more: d: a folder")
        refuse(t, "more none", "more: none: no such file or folder")
        refuse(t, "more /proc/1/info", "more: /proc/1/info: a database: use dbget")


@on_board
def test_more_copies(computer):
    """Without a terminal at its output, or in the background, it is a copy."""
    text = "".join(f"{line}\n" for line in lines(1, 100))
    computer.write_file("/tmp/lines", text.encode())
    shell.run(computer, "more lines", text)
    shell.run(computer, "more < lines | more", text)
    shell.run(computer, "more none", "", "more: none: no such file or folder\nresult 1\n", 1)
    with shell.terminal(computer) as t:
        t.type("more lines | cat\r")
        t.wait("line 100\r\n")
        t.wait_line("")
        t.type("more lines &\r")
        t.wait("line 100\r\n")
        t.type("\x15\x0cecho a\r")
        t.wait("a\r\n")
        check(ENTER_SCREEN not in t.raw, "it took no keys")


@on_board
def test_more_ctrl_c(computer):
    """While it reads, before anything shows."""
    with shell.terminal(computer) as t:
        t.type("./child wait | more\r")
        t.wait_front(2)
        t.type("\x03")
        t.wait("^C\r\n")
        t.wait_line("")
        t.check_settings(lines=False)
        shell.wait_none_runs(computer)
