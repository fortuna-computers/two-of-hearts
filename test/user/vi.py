"""The editor vi, on the monitor, in the program terminal. Its commands without a screen: tools.py, test_ex."""
import contextlib
import importlib.util
from pathlib import Path

from pc_link import WRITE
from pc_link.user_test import check, only_emulator


def load(name):
    """Another file of tests, for what it has."""
    spec = importlib.util.spec_from_file_location(f"{name}_tests", Path(__file__).with_name(f"{name}.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


sh, terminal = load("sh"), load("terminal")

VI, SLEEP = "/rom/bin/vi", "/rom/bin/sleep"
PROMPT = "/tmp$"
CONTINUE = "[enter to continue]"
STACK_MOST = 48 * 1024  # of its 64 KB


@contextlib.contextmanager
def shell(computer, **env):
    """sh in the program terminal."""
    with terminal.terminal_with(computer, sh.SH, folder="/tmp", env={"PATH": "/rom/bin", **env}) as program:
        terminal.wait_screen(computer, PROMPT)
        yield
        computer.type("exit 0\n")
        terminal.check_end(program, 0)


def wait_lines(computer, *lines, cursor=None, last=None):
    """Until the screen has these lines of a file, and no others, with the cursor there. last: what its last row begins with."""
    def good(screen):
        rows = screen.rows
        return (rows[:len(lines)] == list(lines) and all(row == "~" for row in rows[len(lines):-1])
                and (not cursor or screen.cursor == cursor) and (not last or rows[-1].startswith(last)))
    return terminal.wait_screen_of(computer, good, f"{lines}, {cursor}, {last}")


def check_file(computer, path, text):
    found = computer.read_file(path).decode()
    check(found == text, f"{path} has {found!r}, not {text!r}")


def leave(computer, command=":q"):
    computer.type(f"{command}\n")
    sh.wait_running(computer, 0, VI)


@only_emulator
def test_edit(computer):
    computer.write_file("/tmp/file", b"one\ntwo\nthree\n")
    with shell(computer):
        computer.type("vi file\n")
        wait_lines(computer, "one", "two", "three", cursor=(0, 0), last="R0003 <file")
        computer.type("ié and ")
        wait_lines(computer, "é and one", "two", "three", cursor=(6, 0), last="I")
        computer.press("ES")
        wait_lines(computer, "é and one", "two", "three", cursor=(5, 0), last="N")
        computer.type(":q\n")
        wait_lines(computer, "é and one", "two", "three", last="q: buffer modified")  # after only one change
        computer.press("DN")
        computer.type("dd")
        wait_lines(computer, "é and one", "three", cursor=(0, 1))
        computer.type("u")
        wait_lines(computer, "é and one", "two", "three")
        computer.type("/ee\n")
        wait_lines(computer, "é and one", "two", "three", cursor=(3, 2))
        computer.type(":w\n")
        wait_lines(computer, "é and one", "two", "three", last="W0003 >file")
        check_file(computer, "/tmp/file", "é and one\ntwo\nthree\n")
        computer.press("c+Z")  # does nothing
        leave(computer)
        terminal.wait_screen(computer, f"{PROMPT} vi file\n{PROMPT}", (len(PROMPT) + 1, 1))


@only_emulator
def test_keys(computer):
    """Those that move, in each mode."""
    lines = [f"line {i}" for i in range(100)]
    computer.write_file("/tmp/file", "".join(f"{line}\n" for line in lines).encode())
    with shell(computer):
        computer.type("vi file\n")
        rows = wait_lines(computer, *lines[:terminal.Screen(computer).row_count - 1], last="R0100").row_count - 1

        def at(key, column, row, first=0):
            computer.press(key)
            wait_lines(computer, *lines[first:first + rows], cursor=(column, row))

        at("ED", 5, 0)
        at("LT", 4, 0)
        at("DN", 4, 1)
        at("RT", 5, 1)
        at("UP", 5, 0)
        at("HM", 0, 0)
        computer.press("PD")
        wait_lines(computer, *lines[rows - 1:][:rows])
        computer.press("PU")
        wait_lines(computer, *lines[:rows])
        computer.type("1G0iab")
        lines[0] = "abline 0"
        wait_lines(computer, *lines[:rows], cursor=(2, 0), last="I")
        at("DN", 1, 1)  # it ends the insertion, which goes one back, and moves
        wait_lines(computer, *lines[:rows], last="N")
        # In a prompt it ends that, and what is left of its code changes nothing.
        for key in ("UP", "PD", "DL"):
            computer.type(":s")
            wait_lines(computer, *lines[:rows], last=":s")
            at(key, 1, 1)
        leave(computer, ":q!")


@only_emulator
def test_commands(computer):
    """:! and filters, and Ctrl-C, which ends all that runs, but not vi."""
    computer.write_file("/tmp/file", b"b\nc\na\n")
    with shell(computer):
        computer.type("vi file\n")
        wait_lines(computer, "b", "c", "a", last="R0003")
        computer.type(":!echo from a shell\n")
        text = terminal.wait_text(computer, CONTINUE).text
        check("\nfrom a shell\n" in text, text)
        computer.type("\n")
        wait_lines(computer, "b", "c", "a")
        computer.type(":!cat\n")
        sh.wait_running(computer, 1, "/rom/bin/cat")
        computer.type("typed\n")
        terminal.wait_text(computer, "typed\ntyped\n")
        computer.press("c+D")
        terminal.wait_text(computer, CONTINUE)
        computer.type("\n")
        wait_lines(computer, "b", "c", "a")
        computer.type(":!sleep 1000\n")
        sh.wait_running(computer, 1, SLEEP)
        computer.press("c+C")
        terminal.wait_text(computer, CONTINUE)
        sh.wait_running(computer, 0, SLEEP)
        computer.type("\n")
        wait_lines(computer, "b", "c", "a")
        computer.type(":%!sort\n")
        wait_lines(computer, "a", "b", "c")
        computer.type("1G!jtr a-z A-Z\n")
        wait_lines(computer, "A", "B", "c")
        computer.type(":r !echo more\n")  # no key has to follow
        wait_lines(computer, "A", "more", "B", "c")
        computer.type(":%!sleep 1000\n")
        sh.wait_running(computer, 1, SLEEP)
        computer.press("c+C")
        sh.wait_running(computer, 0, SLEEP)
        wait_lines(computer)  # it gave nothing
        computer.type("u")
        wait_lines(computer, "A", "more", "B", "c")
        computer.press("c+C")  # a key again
        leave(computer, ":wq")
        check_file(computer, "/tmp/file", "A\nmore\nB\nc\n")


@only_emulator
def test_size(computer):
    """Another one, also while it inserts, which ends that."""
    with computer.open_database("/dev/screen/settings") as settings:
        first = settings["width"], settings["height"]
    other = (800, 600) if first != (800, 600) else (848, 480)

    def change(size):
        with computer.open_database("/dev/screen/settings", WRITE) as settings:
            settings["width"], settings["height"] = size

    computer.write_file("/tmp/file", b"a\n")
    try:
        with shell(computer):
            computer.type("vi file\n")
            wait_lines(computer, "a", last="R0001")
            change(other)
            wait_lines(computer, "a", last="N")
            computer.type("ib")
            wait_lines(computer, "ba", last="I")
            change(first)
            wait_lines(computer, "ba", last="N")
            leave(computer, ":q!")
    finally:
        change(first)


@only_emulator
def test_lost_terminal(computer):
    """Without it vi ends too, and doesn't ask for keys for ever."""
    computer.write_file("/tmp/file", b"a\n")
    with terminal.terminal_with(computer, VI, "file", folder="/tmp") as program:
        wait_lines(computer, "a", last="R0001")
        program.end()
        sh.wait_running(computer, 0, VI)


@only_emulator
def test_settings(computer):
    """Of ~/.neatvi, or else of EXINIT. And a program in C, with its colors, leaves enough of the stack."""
    computer.make_folder("/tmp/home")
    computer.write_file("/tmp/home/.neatvi", b"ec from the file\n")
    computer.write_file("/tmp/file", b"a\n")
    source = "/* text */\n" + "static int x = call(\"a\", 'b', 0x10); // " + "word " * 30 + "\n"
    computer.write_file("/tmp/source.c", source.encode())
    with shell(computer, HOME="/tmp/home"):
        computer.type("vi file\n")
        wait_lines(computer, "a", last="from the file")
        computer.type(":e source.c\n")
        screen = terminal.wait_text(computer, "static int x")
        row = next(i for i, text in enumerate(screen.rows) if text.startswith("static"))
        inks = {cell[1] for cell in screen.cells[row * screen.columns:][:screen.columns]}
        check(len(inks) > 3, f"the colors: {inks}")
        [number] = sh.list_running(computer, VI)
        used = sh.stack_used(computer, number)
        check(used < STACK_MOST, f"it used {used} bytes")
        leave(computer)
    with shell(computer, HOME="/tmp/home", EXINIT="ec from the variable"):
        computer.type("vi file\n")
        wait_lines(computer, "a", last="from the variable")
        leave(computer)
