"""The program shell, on both: lines with -c and from its input, and in a pty, where the test is the terminal. How a
line is read: test/pc/shell-words.c."""
import codecs
import contextlib
import re
import struct
import time

from pc_link import READ, WRITE, Ended, Refused, TimeLimit
from pc_link.user_test import check, on_board, program_file, soon

SHELL = "/rom/bin/shell"
CHILD = "/tmp/child"
PIPED = 1 << 20  # bytes
HEART = "\x1b[31m\u2665\x1b[0m"
BACK = "\x1b[0m\x1b[?25h\x1b[?1047l"  # what the shell writes after each program
HELP, PROMPT = "help lists the commands.", "/tmp \u2665> "


def read_all(stream):
    data = b""
    while (piece := stream.read(seconds=soon())) is not None:
        data += piece
    return data.decode()


def start(computer, *arguments, **options):
    return computer.start_program(SHELL, *arguments, **{"folder": "/tmp", "pipes": ("output", "error"), **options})


def check_program(program, output, error="", result=0):
    """What it wrote until its end, and its result."""
    found = read_all(program.output), read_all(program.error), program.wait(soon())
    check(found == (output, error, Ended("finished", result)), f"{found}, not {(output, error, result)}")


def run(computer, line, output, error="", result=0, **options):
    check_program(start(computer, "-c", line, **options), output, error, result)


def put_child(computer):
    computer.write_file(CHILD, program_file("shell-child"))


def list_running(computer):
    """The numbers of the programs of the tests."""
    found = []
    with computer.open_database("/proc") as programs:
        numbers = [name for name in programs.keys() if name.isdigit()]
    for number in numbers:
        try:
            with computer.open_database(f"/proc/{number}/info") as info:
                if info["path"] == CHILD:
                    found.append(int(number))
        except Refused:  # it has just ended
            pass
    return found


def wait_none_runs(computer):
    limit = time.monotonic() + soon()
    while left := list_running(computer):
        check(time.monotonic() < limit, f"these don't end: {left}")
        time.sleep(0.02)


# ---- Without a terminal ----

@on_board
def test_words(computer):
    put_child(computer)
    run(computer, "child", "", "child: no such command\n", 1)  # the folder where it is isn't in PATH
    run(computer, "./child arguments a  \"b  c\" '|' \"\" \"\\\"\"", "<a><b  c><|><><\">\n")
    run(computer, "/tmp/child result 3", "", "result 3\n", 3)
    run(computer, "./child crash", "", "crashed, the log says why\n", 1)
    run(computer, "", "")
    run(computer, "./child arguments 'a", "", "a quote isn't closed\n", 1)
    run(computer, "./none", "", "./none: no such file or folder\n", 1)
    run(computer, '""', "", '"": no such command\n', 1)
    computer.write_file("/tmp/text", b"just text")
    run(computer, "./text", "", "./text: not a program\n", 1)


@on_board
def test_own_commands(computer):
    run(computer, "echo", "\n")
    run(computer, 'echo a   b "c  d"', "a b c  d\n")
    run(computer, "env", "A=1\nB=2 3\n", env={"B": "2 3", "A": "1"})
    run(computer, "env B", "2 3\n", env={"B": "2 3", "A": "1"})
    run(computer, "env C", "", "env: C: no such variable\nresult 1\n", 1)
    run(computer, "env -d", "", "usage: env [NAME [VALUE] | -d NAME]\nresult 2\n", 2)
    run(computer, "env A=B c", "", "env: A=B: not a name for a variable\nresult 1\n", 1)
    run(computer, "help cd", "cd [PATH]\ngoes to a folder, or home\n")
    run(computer, "help none", "", "help: none: no such command\nresult 1\n", 1)
    run(computer, "exit 300", "", "", 300)
    run(computer, "exit x", "", "usage: exit [RESULT]\nresult 2\n", 2)
    program = start(computer, "-c", "help")
    text = read_all(program.output)
    check(all(f"{name} " in text for name in ("cd", "echo", "env", "exit", "help")), f"help: {text!r}")
    check_program(start(computer, "x"), "", "usage: shell [-c LINE]\n", 2)


@on_board
def test_input(computer):
    """Lines from the input. The programs read what follows their line."""
    put_child(computer)
    computer.make_folder("/tmp/in")
    program = start(computer, pipes=("input", "output", "error"), env={"HOME": "/tmp"})
    program.input.write(b"cd in\nenv A b\n../child copy 6\nfirst\nenv | ../child copy\ncd none\ncd\n./child arguments a\n"
                        b"env -d A\nenv\nenv B c > /dev/null\nenv B\necho last")
    program.input.close()
    check_program(program, "first\nA=b\nHOME=/tmp\n<a>\nHOME=/tmp\nlast\n",
                  "cd: none: no such file or folder\nresult 1\nenv: B: no such variable\nresult 1\n")
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(b"cd\n./child result 1\nexit 7\necho never\n")  # without HOME, to /
    check_program(program, "", "./child: no such file or folder\n", 7)
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(b"echo " + b"a" * 65536 + b"\necho b\necho " + b"a" * 20000 + b"\n")
    program.input.close()
    check_program(program, "b\n", "a line of more than 64 KB isn't run\necho: too many arguments\n")


@on_board
def test_path(computer):
    """The first folder of PATH that has the file. On the board the card is the user's, so all goes away again."""
    put_child(computer)
    child = program_file("shell-child")
    had_folder = any(entry.name == "bin" for entry in computer.list("/sd"))
    if not had_folder:
        computer.make_folder("/sd/bin")
    try:
        check(not any(entry.name in ("play", "shell-test") for entry in computer.list("/sd/bin")), "/sd/bin has play")
        try:
            computer.write_file("/sd/bin/play", child)
            computer.write_file("/sd/bin/shell-test", child)
            run(computer, "shell-test arguments a", "<a>\n")
            run(computer, "play", "", "usage: play [-q] FILE...\nresult 2\n", 2)  # that of /rom/bin
            run(computer, "play arguments a", "<a>\n", env={"PATH": "/sd/bin:/rom/bin"})
            run(computer, "shell-test result 1", "", "shell-test: no such command\n", 1, env={"PATH": "/none::/rom/bin"})
        finally:
            for name in ("play", "shell-test"):
                with contextlib.suppress(Refused):
                    computer.remove(f"/sd/bin/{name}")
    finally:
        if not had_folder:
            computer.remove("/sd/bin")


@on_board
def test_pipes(computer):
    put_child(computer)
    run(computer, "echo a b | ./child copy | ./child copy", "a b\n")
    run(computer, "echo a | ./child result 4", "", "result 4\n", 4)
    run(computer, "./child result 4 | echo b", "b\n")  # only the last one's counts
    run(computer, "./child print | ./child copy 10", "more\nmore\n")  # who reads ends first
    run(computer, "echo a" + " | ./child copy" * 15, "a\n")
    run(computer, "echo a" + " | ./child copy" * 16, "", "more than 16 commands\n", 1)
    run(computer, "echo a | none | ./child copy", "", "none: no such command\n", 1)
    run(computer, "./child wait | /tmp/none", "", "/tmp/none: no such file or folder\n", 1)
    wait_none_runs(computer)  # what had started was stopped


@on_board
def test_large_pipe(computer):
    put_child(computer)
    data = bytes(range(256)) * (PIPED // 256)
    computer.write_file("/tmp/data", data)
    run(computer, "./child copy <data | ./child copy | ./child copy >copied", "")
    check(computer.read_file("/tmp/copied") == data, "all of it came through")


@on_board
def test_files(computer):
    put_child(computer)
    run(computer, "echo first >a", "")
    run(computer, "echo second >> a", "")
    run(computer, "./child copy <a", "first\nsecond\n")
    run(computer, ">a echo third", "")
    run(computer, "./child error 2>e >o", "")
    run(computer, "./child copy < e | ./child copy", "in error\n")
    check(computer.read_file("/tmp/a") == b"third\n" and computer.read_file("/tmp/o") == b"", "each file")
    run(computer, "none >a", "", "none: no such command\n", 1)
    check(computer.read_file("/tmp/a") == b"third\n", "a line that doesn't run empties nothing")
    run(computer, "echo a >/tmp", "", error_of(computer, "/tmp"), 1)
    run(computer, "echo a >/rom/a", "", error_of(computer, "/rom/a"), 1)
    run(computer, "echo a >/none/a", "", error_of(computer, "/none/a"), 1)
    run(computer, "./child copy <none", "", "none: no such file or folder\n", 1)
    run(computer, "echo a >", "", "no file name after >\n", 1)


def error_of(computer, path):
    """What opening it to write says, as the shell writes it."""
    try:
        computer.write_file(path, b"a")
    except Refused as error:
        return f"{path}: {error.text}\n"
    check(False, f"{path} can be written")


@on_board
def test_full_disk(computer):
    before = computer.value("ramdisk.keep_free").text
    computer.write_file("/tmp/full", b"")
    try:
        computer.change("ramdisk.keep_free", "1000000000")
        run(computer, "echo a >full", "", "echo: No space left on device\nresult 1\n", 1)
    finally:
        computer.change("ramdisk.keep_free", before)


@on_board
def test_wildcards(computer):
    put_child(computer)
    for folder in ("w", "w/one", "w/two", "w/.three"):
        computer.make_folder(f"/tmp/{folder}")
    for file in ("b.txt", "a.txt", "é.txt", "ab.txt", "B.txt", ".c.txt", "*", "one/x", "two/x", "two/y"):
        computer.write_file(f"/tmp/w/{file}", b"text\n")
    options = {"folder": "/tmp/w"}
    for pattern, wanted in (
            ("*.txt", "<B.txt><a.txt><ab.txt><b.txt><é.txt>"), ("?.txt", "<B.txt><a.txt><b.txt><é.txt>"),
            (".*.txt", "<.c.txt>"), ("'*'", "<*>"), ("\"*\"*", "<*>"), ("*/x", "<one/x><two/x>"),
            ("*/", "<one/><two/>"), ("t?o/*", "<two/x><two/y>"), ("../w//two/*", "<../w//two/x><../w//two/y>"),
            ("/tmp/w/o*", "</tmp/w/one>"), ("/t?p/w/*/y", "</tmp/w/two/y>"), ("a* b*", "<a.txt><ab.txt><b.txt>")):
        run(computer, f"../child arguments {pattern}", f"{wanted}\n", **options)
    for pattern in ("*.mp3", "none/*", "*/none", "a.txt/*"):
        run(computer, f"../child arguments {pattern}", "", f"{pattern}: nothing fits\n", 1, **options)
    run(computer, "../child copy <a.*", "text\n", **options)
    run(computer, "echo a >*.txt", "", "*.txt: more than one file fits\n", 1, **options)
    run(computer, "echo a >n*", "", "n*: nothing fits\n", 1, **options)
    run(computer, "*", "", "*: no such command\n", 1, **options)


@on_board
def test_too_many_arguments(computer):
    computer.make_folder("/tmp/many")
    for i in range(70):
        computer.write_file(f"/tmp/many/{i:0240}", b"")
    run(computer, "echo many/*", "", "echo: too many arguments\n", 1)


@on_board
def test_background(computer):
    """What ended is told before the next line, here an empty one."""
    put_child(computer)
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(b"./child copy &\n")  # its input ends at once, and isn't the shell's
    told = Told(program)
    number = told.number()
    wait_none_runs(computer)
    program.input.write(b"\n./child result 3 | ./child result 2 &\n")
    other = told.number(f"[{number}] ended\n")
    wait_none_runs(computer)
    program.input.write(b"\n./child crash &\n")
    crashed = told.number(f"[{other}] result 2\n")
    wait_none_runs(computer)
    program.input.write(b"\n./child wait &\n")
    waits = told.number(f"[{crashed}] crashed, the log says why\n")
    program.wait_output("waiting\n", soon())
    program.input.write(b"echo on\n")
    program.wait_output("on\n", soon())
    check(list_running(computer) == [int(waits)], "it still runs")
    computer.remove(f"/proc/{waits}")
    wait_none_runs(computer)
    program.input.write(b"\n./child wait &\n")
    left = told.number(f"[{waits}] stopped\n")
    program.wait_output("waiting\n", soon())
    program.input.write(b"exit\n")
    end = program.wait(soon())  # its output goes on with the one that is left
    check(end == Ended("finished", 0), f"its end: {end}")
    check(list_running(computer) == [int(left)], "exit leaves it")


class Told:
    """What a shell writes to its error about its background jobs, checked in order. A job can end before the shell
    reads its next line, and is then told at once, maybe in the same piece as its number: what wasn't checked yet of
    a piece is kept."""

    def __init__(self, program):
        self.program, self.unread = program, ""

    def number(self, before=""):
        """That of "[14]", which comes after this text."""
        while len(self.unread) <= len(before) or "\n" not in self.unread[len(before):]:
            self.unread += self.program.error.read(seconds=soon()).decode()
        found = re.match(re.escape(before) + r"\[(\d+)\]\n", self.unread)
        check(found, f"{self.unread!r} begins with {before!r} and a number")
        self.unread = self.unread[found.end():]
        return found[1]


@on_board
def test_stop(computer):
    """It ends its children, also those in the background."""
    put_child(computer)
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(b"./child wait &\n")
    program.wait_output("waiting\n", soon())
    program.input.write(b"./child wait | ./child copy\n")
    program.wait_output("waiting\n", soon())
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("finished", 0), f"while it waits: {end}")
    wait_none_runs(computer)
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(b"echo a\n")
    program.wait_output("a\n", soon())
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("finished", 0), f"while it reads: {end}")


# ---- In a terminal ----

class Screen:
    """What a terminal shows of the codes that the shell writes."""

    CODES = re.compile("\x1b\\[([?0-9;]*)([A-Za-z])")

    def __init__(self, columns, rows):
        self.columns, self.row_count = columns, rows
        self.rows, self.row, self.column = [""], 0, 0
        self._unread = ""

    def _change_screen(self, other):
        """To the one for full screens, which begins empty, or back to what was there."""
        if other:
            self._kept = self.rows, self.row, self.column
            self.rows, self.row, self.column = [""] * self.row_count, 0, 0
        else:
            self.rows, self.row, self.column = self._kept

    def resize(self, columns, rows=None):
        self.columns, self.row_count = columns, rows or self.row_count
        self.rows = [row[:columns] for row in self.rows][:rows]
        self.column = min(self.column, columns - 1)

    def write(self, text):
        text, self._unread = self._unread + text, ""
        at = 0
        while at < len(text):
            if text[at] != "\x1b":
                self._put(text[at])
                at += 1
            elif match := self.CODES.match(text, at):
                self._do(match[2], match[1])
                at = match.end()
            else:  # the rest of it comes later
                check(len(text) - at < 10, f"a code: {text[at:at + 10]!r}")
                self._unread = text[at:]
                return

    def _put(self, character):
        if character == "\r":
            self.column = 0
        elif character == "\n":
            self._go_down()
        else:
            if self.column == self.columns:
                self.column = 0
                self._go_down()
            row = self.rows[self.row].ljust(self.column)
            self.rows[self.row] = row[:self.column] + character + row[self.column + 1:]
            self.column += 1

    def _go_down(self):
        self.row += 1
        if self.row == len(self.rows):
            self.rows.append("")
        if self.row == self.row_count:
            self.row -= 1
            del self.rows[0]

    def _do(self, code, number):
        if code == "K":
            self.rows[self.row] = self.rows[self.row][:self.column]
        elif code == "G":
            self.column = int(number) - 1
        elif code == "H":
            row, column = number.split(";") if number else (1, 1)
            self.row, self.column = int(row) - 1, int(column) - 1
            self.rows += [""] * (self.row + 1 - len(self.rows))
        elif number == "?1049":
            self._change_screen(other=code == "h")
        elif code == "J":
            self.rows = [""] * (self.row + 1)
        else:
            check(code == "m" or number.startswith("?"), f"an unknown code: {number}{code}")


class Terminal:
    """A pty, with a shell in it."""

    def __init__(self, computer, *arguments, **env):
        self._computer, self.raw, self.screen = computer, "", Screen(80, 24)
        self._decoder = codecs.getincrementaldecoder("utf-8")()
        folder = f"/proc/{computer.own_number()}/shared"
        self.path = f"{folder}/shell-test"
        with computer.open_database(folder, WRITE) as shared:
            shared["shell-test"] = {}
            shared["shell-test/type"] = "pty"
            shared["shell-test/columns"], shared["shell-test/rows"] = self.screen.columns, self.screen.row_count
        self.keys = computer.open_stream(f"{self.path}/input", WRITE)
        self._output = computer.open_stream(f"{self.path}/output", READ)
        with computer.open_stream(f"{self.path}/input", READ) as its_input, \
                computer.open_stream(f"{self.path}/output", WRITE) as its_output:
            self.shell = computer.start_program(
                SHELL, *arguments, folder="/tmp", env={"TERMINAL": self.path, "PATH": "/rom/bin", **env},
                inherited={"input": its_input, "output": its_output, "error": its_output})

    def type(self, text):
        self.keys.write(text.encode())

    def _wait(self, is_right, describe):
        limit = time.monotonic() + soon()
        while not is_right():
            try:
                text = self._decoder.decode(self._output.read(seconds=max(limit - time.monotonic(), 0)))
            except TimeLimit:
                check(False, f"{describe()}, not as the screen: {self.screen.rows}, cursor {self.screen.column}")
            self.raw += text
            self.screen.write(text)

    def wait(self, text):
        """Until this is in what was written since the last wait."""
        self._wait(lambda: text in self.raw, lambda: repr(text))
        self.raw = self.raw[self.raw.index(text) + len(text):]

    def wait_screen(self, *rows):
        """Until these are all its rows. Spaces at their ends don't count."""
        rows = [row.rstrip() for row in rows]
        self._wait(lambda: [row.rstrip() for row in self.screen.rows] == rows, lambda: repr(rows))

    def wait_line(self, text, cursor=None, folder="/tmp"):
        """Until the cursor's row is a prompt with this, and the cursor there, or at its end."""
        start = f"{folder} \u2665> "
        column = len(start) + (len(text) if cursor is None else cursor)
        self._wait(lambda: self.screen.rows[self.screen.row].rstrip() == (start + text).rstrip()
                   and self.screen.column == column, lambda: repr((start + text, column)))

    def resize(self, columns, rows=None):
        self.screen.resize(columns, rows)
        with self._computer.open_database(f"{self.path}/settings", WRITE) as settings:
            settings["columns"] = columns
            if rows:
                settings["rows"] = rows

    def check_settings(self, lines):
        """lines: as programs get it, and not as at the prompt."""
        wanted = {"lines": lines, "echo": lines, "ctrl_c_as_key": False, "newlines": True}
        with self._computer.open_database(f"{self.path}/settings") as settings:
            found = {key: settings[key] for key in wanted}
            front = settings.keys("foreground")
        check(found == wanted and front == [], f"the settings: {found}, {front}")

    def front(self):
        with self._computer.open_database(f"{self.path}/settings") as settings:
            return [settings[f"foreground/{key}"] for key in settings.keys("foreground")]

    def wait_front(self, count):
        limit = time.monotonic() + soon()
        while len(front := self.front()) != count:
            check(time.monotonic() < limit, f"in front: {front}, not {count}")
            time.sleep(0.02)
        return front

    def check_end(self, result):
        end = self.shell.wait(soon())
        check(end == Ended("finished", result), f"the shell ends with {result}: {end}")

    def close(self):
        self.keys.close()
        self._output.close()
        self._computer.remove(self.path)


@contextlib.contextmanager
def terminal(computer, *arguments, **env):
    """At its first prompt."""
    put_child(computer)
    opened = Terminal(computer, *arguments, **env)
    try:
        opened.wait_screen(HELP, PROMPT)
        yield opened
    finally:
        opened.close()


@on_board
def test_prompt(computer):
    with terminal(computer, HOME="/rom") as t:
        check(f"/tmp {HEART}> " in t.raw, f"the colors: {t.raw!r}")
        t.check_settings(lines=False)
        t.type("echo a\r")
        t.wait_screen(HELP, PROMPT + "echo a", "a", PROMPT)
        t.type("cd\r")
        t.wait_line("", folder="/rom")
        t.type("none\r/tmp/child result 3\r")
        t.wait_screen(HELP, PROMPT + "echo a", "a", PROMPT + "cd", "/rom \u2665> none", "none: no such command",
                      "/rom \u2665> /tmp/child result 3", "result 3", "/rom \u2665>")
        t.type("a\x04")  # only in an empty line
        t.wait_line("a", folder="/rom")
        t.type("\x7f\x04")
        t.check_end(0)
        t.check_settings(lines=True)


@on_board
def test_long_folder(computer):
    """Its end shows, in a third of the row."""
    computer.make_folder("/tmp/" + "a" * 30)
    computer.make_folder("/tmp/" + "a" * 30 + "/b")
    with terminal(computer) as t:
        t.type("cd " + "a" * 30 + "/b\r")
        t.wait_line("", folder="..." + "a" * 21 + "/b")
        t.type("env A " + "1" * 60)
        t.wait_line("1" * 48, folder="..." + "a" * 21 + "/b")


@on_board
def test_ctrl_c(computer):
    """It ends what is in front, and neither the shell nor what is in the background."""
    with terminal(computer) as t:
        t.type("./child wait &\r")
        t.wait("\r\n[")
        t.wait("waiting\r\n")
        number, = list_running(computer)
        t.type("./child wait | ./child copy\r")
        t.wait("waiting\r\n")
        check(number not in t.wait_front(2), "only those in front")
        t.type("\x03")
        t.wait(f"^C\r\n{BACK}")
        t.wait_line("")
        t.check_settings(lines=False)
        check(list_running(computer) == [number], "the one in the background goes on")
        t.type("./child ignore\r")
        t.wait("ignoring\r\n")
        t.wait_front(1)
        t.type("\x03")
        t.wait(f"^C\r\na stop came\r\n{BACK}result 5\r\n")
        t.wait_line("")
        t.type("exit 2\r")
        t.check_end(2)


@on_board
def test_spoiled_terminal(computer):
    """The settings, after a program that changed them and crashed."""
    with terminal(computer) as t:
        t.type("./child spoil\r")
        t.wait(f"{BACK}crashed, the log says why\r\n")
        t.wait_screen(HELP, PROMPT + "./child spoil", "crashed, the log says why", PROMPT)
        t.check_settings(lines=False)
        t.type("echo a\r")
        t.wait_screen(HELP, PROMPT + "./child spoil", "crashed, the log says why", PROMPT + "echo a", "a", PROMPT)


@on_board
def test_stop_in_terminal(computer):
    with terminal(computer) as t:
        t.type("./child wait\r")
        t.wait("waiting\r\n")
        t.shell.ask_to_stop()
        t.check_end(0)
        wait_none_runs(computer)
    with terminal(computer) as t:
        t.shell.ask_to_stop()
        t.check_end(0)
        t.check_settings(lines=True)


@on_board
def test_shell_in_shell(computer):
    with terminal(computer) as t:
        t.type("shell\r")
        t.wait_screen(HELP, PROMPT + "shell", HELP, PROMPT)
        t.type("exit 3\r")
        t.wait_screen(HELP, PROMPT + "shell", HELP, PROMPT + "exit 3", "result 3", PROMPT)
        t.type("\x1b[A")
        t.wait_line("shell")


# ---- Typing ----

UP, DOWN, RIGHT, LEFT, HOME, END, DELETE = (f"\x1b[{code}" for code in ("A", "B", "C", "D", "H", "F", "3~"))


@on_board
def test_keys(computer):
    with terminal(computer) as t:
        for keys, line, cursor in (
                ("bcé", "bcé", 3), (HOME, "bcé", 0), ("a", "abcé", 1), (RIGHT, "abcé", 2), (END, "abcé", 4),
                (LEFT + LEFT, "abcé", 2), ("\x7f", "acé", 1), (DELETE, "aé", 1), (DELETE, "a", 1), (LEFT * 3, "a", 0),
                ("\x7f", "a", 0), (RIGHT * 3 + DELETE, "a", 1), ("\x15", "", 0), ("xyz\x03", "", 0),
                ("x\x01\x1b[15~\x1b[5~y", "xy", 2)):  # what has no use
            t.type(keys)
            t.wait_line(line, cursor)
        t.type("\x1b")
        time.sleep(0.5)  # a lone Escape: what follows isn't a code
        t.type("[A")
        t.wait_line("xy[A")
        t.wait_screen(HELP, PROMPT + "xy[A")
        t.type("\x0c")
        t.wait_screen(PROMPT + "xy[A")
        t.wait_line("xy[A")
        t.type("\x15echo ac" + LEFT + "b\r")  # Enter, with the cursor inside
        t.wait_screen(PROMPT + "echo abc", "abc", PROMPT)


@on_board
def test_earlier_lines(computer):
    with terminal(computer) as t:
        t.type("".join(f"env A {i}\r" for i in range(101)) + "draft")
        t.wait_line("draft")
        t.type(UP)
        t.wait_line("env A 100")
        t.type(UP * 99)
        t.wait_line("env A 1")
        t.type(UP)
        t.type("2")
        t.wait_line("env A 12")  # there is none before
        t.type(DOWN)
        t.type("\r")
        t.wait_line("")
        t.type("env A\r")
        t.wait("\r\n12\r\n")
        t.type("new" + UP * 2 + DOWN)
        t.wait_line("env A")
        t.type(DOWN)
        t.wait_line("new")


@on_board
def test_tab(computer):
    computer.make_folder("/tmp/music")
    computer.make_folder("/tmp/music/two words")
    computer.make_folder("/tmp/accents")
    for file in ("music/two words/x", "song1.mp3", "song2.mp3", "accents/é", "accents/è", "a&b"):
        computer.write_file(f"/tmp/{file}", b"")
    computer.write_file("/tmp/data.json", b'{"colors": {"red": 1, "text": "%s"}, "a/b": 2}' % (b"long" * 100))
    with terminal(computer) as t:
        for keys, line in (
                ("zz\t\t", "zz"), ("\x15pl\t", "play "), ("so\t", "play song"), ("1\t", "play song1.mp3 "),
                ("\x15ec\t", "echo "), ("mu\t", "echo music/"), ("\t", 'echo "music/two words/'),
                ("\t", 'echo "music/two words/x" '), ("| ter\t", 'echo "music/two words/x" | terminal '),
                ("\x15echo >da\t", "echo >data.json "), ("\x15./ch\t", "./child "), ("\x15/rom/bin/pl\t", "/rom/bin/play "),
                ("\x15echo a&\t", "echo a&"), ("\x15echo 'a&\t", 'echo "a&b" '), ("\x15echo s*\t", "echo s*"),
                ("\x15echo accents/\t", "echo accents/"),
                ("\x15dbget data.json c\t", "dbget data.json colors/"), ("r\t", "dbget data.json colors/red "),
                ("\x15dbset data.json a\t", "dbset data.json a~1b "), ("\x15echo data.json c\t", "echo data.json child ")):
            t.type(keys)
            t.wait_line(line)
        t.type("\x15pl x" + LEFT * 2 + "\t")  # in the middle
        t.wait_line("play  x", 5)
        t.type("\x15\x0cex\t\t")
        t.wait_screen(PROMPT + "ex", "exit  expand  expr", PROMPT + "ex")
        t.type("\x15\x0cecho so\t\t")
        t.wait_screen(PROMPT + "echo song", "song1.mp3  song2.mp3", PROMPT + "echo song")
        t.type("\x15\x0cecho accents/\t\t")
        t.wait_screen(PROMPT + "echo accents/", "accents/è  accents/é", PROMPT + "echo accents/")


@on_board
def test_new_size(computer):
    with terminal(computer) as t:
        t.type("0123456789" * 6)
        t.wait_line("0123456789" * 6)
        t.resize(40)
        t.wait_line("0123456789" * 3)
        t.resize(80)
        t.wait_line("0123456789" * 6)


@on_board
def test_typed_before(computer):
    """What a program didn't read is for the next lines. A text without an end of line stays on the screen."""
    with terminal(computer) as t:
        t.type("./child copy 2\r")
        t.wait_front(1)
        t.type("x\recho b\recho c")
        t.wait("\r\nb\r\n")
        t.wait_line("echo c")
        t.type("\x15\x0c./child copy 3\r")
        t.wait_front(1)
        t.type("abc\r")  # the end of this line is left
        t.wait_screen(PROMPT + "./child copy 3", "abc", "abc", PROMPT, PROMPT)
        t.type("./child copy 2\r")
        t.wait_front(1)
        t.type("x\r\x04")
        t.check_end(0)


@on_board
def test_long_text(computer):
    """Pasted at once. What doesn't fit in the line is ignored."""
    with terminal(computer) as t:
        t.type("echo " + "é" * 400 + "a" * 205)
        t.wait_line("a" * 70)
        t.type("\x0c\r")
        t.wait_screen(PROMPT + "a" * 70, *["é" * 80] * 5, "a" * 80, "a" * 80, "a" * 35, PROMPT)


@on_board
def test_in_terminal(computer):
    """With the keyboard, in the program terminal."""
    def rows():
        with computer.open_database("/dev/screen/settings") as settings:
            columns, count = settings["text_columns"], settings["text_rows"]
        with computer.open_block("/dev/screen/text") as text:
            cells = struct.unpack(f"<{'Hxx' * columns * count}", text.read(0, 4 * columns * count))
        return ["".join(map(chr, cells[at:at + columns])).rstrip() for at in range(0, len(cells), columns)]

    def wait_rows(*wanted):
        limit = time.monotonic() + soon()
        while (found := rows())[:len(wanted)] != [row.rstrip() for row in wanted] or any(found[len(wanted):]):
            check(time.monotonic() < limit, f"on the monitor: {found}, not {wanted}")
            time.sleep(0.02)

    program = computer.start_program("/rom/bin/terminal", SHELL, folder="/tmp", env={"PATH": "/rom/bin"},
                                     pipes=("error",))
    try:
        wait_rows(HELP, PROMPT)
        computer.type("ecH\tho")
        for key in ("LT", "LT", "BS"):
            computer.press(key)
        wait_rows(HELP, PROMPT + "echo")
        computer.press("ED")
        computer.type(" é\n")
        wait_rows(HELP, PROMPT + "echo é", "é", PROMPT)
        computer.press("UP")
        wait_rows(HELP, PROMPT + "echo é", "é", PROMPT + "echo é")
        computer.press("c+U")
        computer.type("term\t")
        wait_rows(HELP, PROMPT + "echo é", "é", PROMPT + "terminal")
        computer.press("c+C")
        computer.press("c+D")
        end = program.wait(soon())
        check(end == Ended("finished", 0), f"its end: {end}")
    finally:
        computer.change("screen.text_mode", "no")
