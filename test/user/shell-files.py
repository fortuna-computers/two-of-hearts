"""The shell's commands for files, on both. How the shell itself works: shell.py."""
import contextlib
import importlib.util
import time
from pathlib import Path

from pc_link import Refused
from pc_link.resources import make_key
from pc_link.user_test import check, on_board, program_file, soon

spec = importlib.util.spec_from_file_location("shell_tests", Path(__file__).with_name("shell.py"))
shell = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shell)


def line(computer, text, output="", error="", result=0, **options):
    """Runs a line. A result other than 0 is also a line of the shell's."""
    if result:
        error += f"result {result}\n"
    shell.run(computer, text, output, error, result, **options)


def names(computer, folder):
    return sorted(entry.name for entry in computer.list(folder))


def make_link(computer, path, to):
    parent, name = path.rsplit("/", 1)
    with computer.open_database(parent, shell.WRITE) as folder:
        folder[make_key(name)] = {}
        folder[make_key(name, "type")] = "link"
        folder[make_key(name, "to")] = to


def set_read_only(computer, path, value):
    parent, name = path.rsplit("/", 1)
    with computer.open_database(parent, shell.WRITE) as folder:
        folder[make_key(name, "read_only")] = value


def check_file(computer, path, data):
    found = computer.read_file(path)
    check(found == data, f"{path}: {found[:80]!r}, not {data[:80]!r}")


@on_board
def test_ls(computer):
    line(computer, "ls", "")
    computer.make_folder("/tmp/d")
    computer.make_folder("/tmp/empty")
    computer.write_file("/tmp/d/b", b"12")
    computer.write_file("/tmp/d/a b", b"")
    make_link(computer, "/tmp/to-d", "d")
    make_link(computer, "/tmp/broken", "none")
    line(computer, "ls d", "a b\nb\n")
    line(computer, "ls to-d", "a b\nb\n")
    line(computer, "ls broken d/b", "broken\nd/b\n")
    line(computer, "ls d/* none empty", "d/a b\nd/b\n", "ls: none: no such file or folder\n", 1)
    line(computer, "ls d empty d", "a b\nb\na b\nb\n")
    line(computer, "ls | cat", "broken\nd\nempty\nto-d\n")
    line(computer, "ls d > list", "")
    check_file(computer, "/tmp/list", b"a b\nb\n")


def done(t):
    """Until the shell is back at its prompt, after a program."""
    t.wait(shell.BACK)
    t.wait_line("")


@on_board
def test_ls_in_terminal(computer):
    computer.make_folder("/tmp/d")
    computer.make_folder("/tmp/d/sub")
    computer.write_file("/tmp/d/song", b"x" * 1234)
    make_link(computer, "/tmp/d/to", "song")
    set_read_only(computer, "/tmp/d/song", True)
    with shell.terminal(computer) as t:
        t.type("ls d\r")
        t.wait("\x1b[94msub\x1b[0m")
        t.wait("\x1b[96mto\x1b[0m")
        t.wait("-> song")
        done(t)
        rows = "\n".join(t.screen.rows)
        check("folder" in rows and "1,234" in rows and "read only" in rows, rows)
        t.type("ls d/song /dev/log\r")
        t.wait("d/song")  # as it is typed
        t.wait("d/song")  # and as ls shows it
        t.wait("stream")
        done(t)
        t.type("mkdir e\r")
        done(t)
        t.type("ls e\r")
        t.wait("nothing here")
        done(t)
    set_read_only(computer, "/tmp/d/song", False)


@on_board
def test_mkdir_and_rm(computer):
    line(computer, "mkdir a b", "")
    line(computer, "mkdir a c none/d", "", "mkdir: a: already exists\nmkdir: none/d: no such file or folder\n", 1)
    check(names(computer, "/tmp") == ["a", "b", "c"], f"{names(computer, '/tmp')}")
    computer.write_file("/tmp/a/x", b"x")
    computer.write_file("/tmp/f", b"f")
    computer.write_file("/tmp/g", b"g")
    make_link(computer, "/tmp/to-f", "f")
    line(computer, "rm to-f", "")
    check("f" in names(computer, "/tmp"), "the link went, not the file")
    line(computer, "rm a none b", "", "rm: a: folder not empty\nrm: none: no such file or folder\n", 1)
    line(computer, "rm . ..", "", "rm: .: not the name of what to remove\nrm: ..: not the name of what to remove\n", 1)
    set_read_only(computer, "/tmp/f", True)
    line(computer, "rm f g", "", "rm: f: read-only\n", 1)
    set_read_only(computer, "/tmp/f", False)
    line(computer, "rm -f ?", "", "rm: a: folder not empty\n", 1)
    check(names(computer, "/tmp") == ["a"], f"{names(computer, '/tmp')}")
    line(computer, "rm", "", "usage: rm [-f] PATH...\n", 2)


@on_board
def test_cp_and_mv(computer):
    computer.write_file("/tmp/one", b"one")
    computer.write_file("/tmp/two", b"two")
    computer.make_folder("/tmp/d")
    line(computer, "cp one copy", "3 bytes copied\n")
    line(computer, "cp one two d", "3 bytes copied\n3 bytes copied\n")
    check(names(computer, "/tmp/d") == ["one", "two"], "both are in the folder")
    line(computer, "cp one two copy", "", "cp: copy: not a folder\n", 1)
    line(computer, "cp -f none one d", "3 bytes copied\n", "cp: none: no such file or folder\n", 1)
    line(computer, "cp one none/x", "", "cp: /tmp/none/x: no such file or folder\n", 1)
    line(computer, "cp one x/", "", "cp: /tmp/x: not a folder\n", 1)
    line(computer, "cp two copy", "", "cp: /tmp/copy exists; cp -f replaces it\n", 1)
    check_file(computer, "/tmp/copy", b"one")
    line(computer, "cp -f two copy", "3 bytes copied\n")
    check_file(computer, "/tmp/copy", b"two")
    line(computer, "cp one one", "", "cp: /tmp/one: bad request\n", 1)
    line(computer, "cp -f one .", "", "cp: /tmp/one: bad request\n", 1)
    make_link(computer, "/tmp/to-one", "one")
    line(computer, "cp to-one one", "", "cp: /tmp/one: bad request\n", 1)
    line(computer, "cp to-one from-link", "3 bytes copied\n")
    check(computer.entry("/tmp/from-link").type == "file", "what the link leads to")
    line(computer, "mv to-one moved-link", "moved\n")
    check(computer.entry("/tmp/moved-link").type == "link", "the link itself")
    line(computer, "cp d d", "", "cp: /tmp/d/d: bad request\n", 1)
    line(computer, "mv one two", "", "mv: /tmp/two exists; mv -f replaces it\n", 1)
    line(computer, "mv -f one two", "moved\n")
    check_file(computer, "/tmp/two", b"one")
    computer.make_folder("/tmp/full")
    computer.make_folder("/tmp/full/d")
    computer.write_file("/tmp/full/d/y", b"y")
    line(computer, "cp d full", "", "cp: /tmp/full/d: folder not empty\n", 1)
    line(computer, "cp copy full/d", "3 bytes copied\n")
    computer.make_folder("/tmp/e")
    line(computer, "cp two e/d", "3 bytes copied\n")
    line(computer, "cp d e", "", "cp: /tmp/e/d: not a folder\n", 1)
    line(computer, "cp -f two copy d", "3 bytes copied\n3 bytes copied\n")
    set_read_only(computer, "/tmp/copy", True)
    line(computer, "cp two copy", "", "cp: /tmp/copy: read-only\n", 1)
    set_read_only(computer, "/tmp/copy", False)
    line(computer, "cp d tree", "9 bytes copied\n")
    line(computer, "mv tree tree2", "moved\n")
    check(names(computer, "/tmp/tree2") == names(computer, "/tmp/d"), "all of it moved")
    line(computer, "cp one", "", "usage: cp [-f] FROM... TO\n", 2)


@on_board
def test_other_device(computer):
    """On the board the card is the user's, so all goes away again."""
    folder = "/sd/shell-files-test"
    computer.make_folder(folder)
    try:
        computer.make_folder("/tmp/d")
        computer.write_file("/tmp/d/x", b"x" * 100)
        line(computer, f"cp d {folder}", "100 bytes copied\n")
        line(computer, f"mv {folder}/d back", "moved\n")
        check_file(computer, "/tmp/back/x", b"x" * 100)
        check(names(computer, folder) == [], "it moved")
    finally:
        for path in (f"{folder}/d/x", f"{folder}/d", folder):
            with contextlib.suppress(Refused):
                computer.remove(path)


@on_board
def test_cat(computer):
    computer.write_file("/tmp/a", b"one\ntwo\n")
    computer.write_file("/tmp/b", bytes(range(256)) * 50)
    computer.make_folder("/tmp/d")
    line(computer, "cat a a", "one\ntwo\n" * 2)
    line(computer, "cat b > c", "")
    check_file(computer, "/tmp/c", bytes(range(256)) * 50)
    line(computer, "cat < a", "one\ntwo\n")
    line(computer, "echo x | cat", "x\n")
    line(computer, "cat a | cat", "one\ntwo\n")
    line(computer, "cat d none a", "one\ntwo\n", "cat: d: a folder\ncat: none: no such file or folder\n", 1)
    line(computer, "cat a >> a", "", "cat: a: it is the output\n", 1)
    line(computer, "cat /proc/1/info", "", "cat: /proc/1/info: a database: use dbget\n", 1)
    line(computer, "cat /dev/null", "")


@on_board
def test_cat_in_terminal(computer):
    computer.write_file("/tmp/a", b"one\r\ntwo")
    computer.write_file("/tmp/b", b"a\x1bb\n")
    computer.write_file("/tmp/empty", b"")
    with shell.terminal(computer) as t:
        t.type("cat a\r")
        t.wait("one\r\ntwo\r\n")
        done(t)
        t.type("cat b empty\r")
        t.wait("cat: b: not text; cat -f shows it anyway")
        t.wait("empty\r\n")
        done(t)
        t.type("cat -f b\r")
        t.wait("a?b\r\n")
        done(t)
        t.type("./child print | cat\r")
        t.wait("more\r\nmore\r\n")
        t.type("\x03")
        done(t)
        t.type("cat\r")
        t.wait_front(1)
        t.type("hello\r")
        t.wait("hello\r\nhello\r\n")
        t.type("\x04")
        done(t)


@on_board
def test_cat_stream(computer):
    """A stream is read until it ends, or until Ctrl-C."""
    with shell.terminal(computer) as t:
        t.type("cat /dev/log\r")
        t.wait_front(1)
        t.type("\x03")
        done(t)


@on_board
def test_write(computer):
    computer.make_folder("/tmp/d")
    line(computer, 'write a "one two"', "8 bytes written\n")
    line(computer, "write a three", "6 bytes written\n")
    check_file(computer, "/tmp/a", b"one two\nthree\n")
    line(computer, "write a one two", "", "write: a text with spaces goes between quotes\n", 2)
    line(computer, "write d x", "", "write: d: is a folder\n", 1)
    line(computer, "write none/a x", "", "write: none/a: no such file or folder\n", 1)
    line(computer, "write /proc/1/info x", "", "write: /proc/1/info: a database: use dbset\n", 1)
    line(computer, "write /dev/null x", "1 byte written\n")


@on_board
def test_ask(computer):
    for name in ("a", "b", "c"):
        computer.write_file(f"/tmp/{name}", name.encode())
    with shell.terminal(computer) as t:
        t.type("cp a b\r")
        t.wait("Replace /tmp/b? y or n")
        t.type("n")
        t.wait("nothing was copied\r\n")
        done(t)
        t.check_settings(lines=False)
        check_file(computer, "/tmp/b", b"b")
        t.type("mv a b\r")
        t.wait("Replace /tmp/b? y or n")
        t.type("y")
        t.wait("moved\r\n")
        done(t)
        check_file(computer, "/tmp/b", b"a")
        t.type("rm b c\r")
        t.wait("Remove 2? y or n")
        t.type("x")
        t.wait("nothing was removed\r\n")
        done(t)
        t.type("rm b c\r")
        t.wait("Remove 2? y or n")
        t.type("y")
        done(t)
        t.check_settings(lines=False)
        check(names(computer, "/tmp") == ["child"], f"{names(computer, '/tmp')}")
        t.type("cp child d\r")
        t.wait("copied\r\n")
        done(t)
        t.type("cp child d\r")
        t.wait("Replace /tmp/d? y or n")
        t.type("\x03")
        done(t)
        t.check_settings(lines=False)


@on_board
def test_cancel(computer):
    """Ctrl-C in a long copy leaves nothing of it. The emulator copies one large file in no time, so this is a folder
    of many small ones. The board's card would take minutes to fill with them, so only the emulator."""
    if program_file("shell-child")[18:20] == b"\xf3\x00":  # a program for RISC-V: the board
        return
    computer.make_folder("/sd/shell-files-one")
    computer.make_folder("/sd/shell-files-many")
    for i in range(250):
        computer.write_file(f"/sd/shell-files-one/{i}", b"x")
    for i in range(64):  # 16,000 files: a copy of several seconds
        computer.copy_file("/sd/shell-files-one", f"/sd/shell-files-many/{i}")
    with shell.terminal(computer) as t:
        t.type("cp /sd/shell-files-many /sd/shell-files-copy\r")
        t.wait("%")
        t.wait("Ctrl-C cancels")
        t.type("\x03")
        t.wait("^C")
        done(t)
        t.check_settings(lines=False)
    limit = time.monotonic() + soon()
    while left := [name for name in names(computer, "/sd") if name.startswith("shell-files-copy")]:
        check(time.monotonic() < limit, f"of the copy there is still: {left}")
        time.sleep(0.05)
