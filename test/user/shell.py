"""The program shell, on both: lines with -c and from its input, and in a pty, where the test is the terminal. How a
line is read: test/pc/shell-words.c."""
import contextlib
import time

from pc_link import READ, WRITE, Ended, Refused, TimeLimit
from pc_link.user_test import check, program_file, soon

SHELL = "/rom/bin/shell"
CHILD = "/tmp/child"
PIPED = 1 << 20  # bytes
HEART = "\x1b[31m\u2665\x1b[0m"
BACK = "\x1b[0m\x1b[?25h\x1b[?1047l"  # what the shell writes after each program
SETTINGS = {"lines": True, "echo": True, "ctrl_c_as_key": False, "newlines": True}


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


def test_large_pipe(computer):
    put_child(computer)
    data = bytes(range(256)) * (PIPED // 256)
    computer.write_file("/tmp/data", data)
    run(computer, "./child copy <data | ./child copy | ./child copy >copied", "")
    check(computer.read_file("/tmp/copied") == data, "all of it came through")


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


def test_full_disk(computer):
    before = computer.value("ramdisk.keep_free").text
    computer.write_file("/tmp/full", b"")
    try:
        computer.change("ramdisk.keep_free", "1000000000")
        run(computer, "echo a >full", "", "echo: No space left on device\nresult 1\n", 1)
    finally:
        computer.change("ramdisk.keep_free", before)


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


def test_too_many_arguments(computer):
    computer.make_folder("/tmp/many")
    for i in range(70):
        computer.write_file(f"/tmp/many/{i:0240}", b"")
    run(computer, "echo many/*", "", "echo: too many arguments\n", 1)


def test_background(computer):
    """What ended is told before the next line, here an empty one."""
    put_child(computer)
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(b"./child copy &\n")  # its input ends at once, and isn't the shell's
    number = int(read_number(program))
    wait_none_runs(computer)
    program.input.write(b"\n./child result 3 | ./child result 2 &\n")
    other = read_number(program, f"[{number}] ended\n")
    wait_none_runs(computer)
    program.input.write(b"\n./child crash &\n")
    crashed = read_number(program, f"[{other}] result 2\n")
    wait_none_runs(computer)
    program.input.write(b"\n./child wait &\n")
    waits = read_number(program, f"[{crashed}] crashed, the log says why\n")
    program.wait_output("waiting\n", soon())
    program.input.write(b"echo on\n")
    program.wait_output("on\n", soon())
    check(list_running(computer) == [int(waits)], "it still runs")
    computer.remove(f"/proc/{waits}")
    wait_none_runs(computer)
    program.input.write(b"\n./child wait &\n")
    left = read_number(program, f"[{waits}] stopped\n")
    program.wait_output("waiting\n", soon())
    program.input.write(b"exit\n")
    end = program.wait(soon())  # its output goes on with the one that is left
    check(end == Ended("finished", 0), f"its end: {end}")
    check(list_running(computer) == [int(left)], "exit leaves it")


def read_number(program, before=""):
    """That of "[14]", after this text, in its error."""
    text = ""
    while not text.endswith("]\n"):
        text += program.error.read(seconds=soon()).decode()
    check(text.startswith(f"{before}["), f"{text!r} begins with {before!r}")
    return text.removeprefix(before)[1:-2]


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

class Terminal:
    """A pty, with a shell in it."""

    def __init__(self, computer, *arguments, **env):
        self._computer, self._unread = computer, ""
        folder = f"/proc/{computer.own_number()}/shared"
        self.path = f"{folder}/shell-test"
        with computer.open_database(folder, WRITE) as shared:
            shared["shell-test"] = {}
            shared["shell-test/type"] = "pty"
            shared["shell-test/columns"], shared["shell-test/rows"] = 80, 24
        self.keys = computer.open_stream(f"{self.path}/input", WRITE)
        self._screen = computer.open_stream(f"{self.path}/output", READ)
        with computer.open_stream(f"{self.path}/input", READ) as its_input, \
                computer.open_stream(f"{self.path}/output", WRITE) as its_output:
            self.shell = computer.start_program(
                SHELL, *arguments, folder="/tmp", env={"TERMINAL": self.path, **env},
                inherited={"input": its_input, "output": its_output, "error": its_output})

    def type(self, text):
        self.keys.write(text.encode())

    def wait(self, text):
        """Returns all until this text, and it."""
        limit = time.monotonic() + soon()
        while text not in self._unread:
            try:
                self._unread += self._screen.read(seconds=max(limit - time.monotonic(), 0)).decode()
            except TimeLimit:
                check(False, f"no {text!r}, but {self._unread!r}")
        at = self._unread.index(text) + len(text)
        found, self._unread = self._unread[:at], self._unread[at:]
        return found

    def check_next(self, text):
        """What comes until the end of this text is only it."""
        found = self.wait(text[-12:])
        check(found == text, f"on the screen: {found!r}, not {text!r}")

    def check_settings(self):
        with self._computer.open_database(f"{self.path}/settings") as settings:
            found = {key: settings[key] for key in SETTINGS}
            front = settings.keys("foreground")
        check(found == SETTINGS and front == [], f"the settings are back: {found}, {front}")

    def front(self):
        with self._computer.open_database(f"{self.path}/settings") as settings:
            return [settings[f"foreground/{key}"] for key in settings.keys("foreground")]

    def wait_front(self, count):
        limit = time.monotonic() + soon()
        while len(front := self.front()) != count:
            check(time.monotonic() < limit, f"in front: {front}, not {count}")
            time.sleep(0.02)
        return front

    def close(self):
        self.keys.close()
        self._screen.close()
        self._computer.remove(self.path)


@contextlib.contextmanager
def terminal(computer, *arguments, **env):
    put_child(computer)
    opened = Terminal(computer, *arguments, **env)
    try:
        yield opened
    finally:
        opened.close()


def prompt(folder="/tmp"):
    return f"{folder} {HEART}> "


def test_prompt(computer):
    with terminal(computer, HOME="/rom") as t:
        t.check_next("help lists the commands.\r\n" + prompt())
        t.type("echo a\r")
        t.check_next(f"echo a\r\na\r\n{BACK}{prompt()}")
        t.type("cd\r")
        t.check_next(f"cd\r\n{prompt('/rom')}")
        t.type("none\r")
        t.check_next(f"none\r\nnone: no such command\r\n{prompt('/rom')}")
        t.type("/tmp/child result 3\r")
        t.check_next(f"/tmp/child result 3\r\n{BACK}result 3\r\n{prompt('/rom')}")
        t.type("\x04")
        t.check_next("\r\n")
        end = t.shell.wait(soon())
        check(end == Ended("finished", 0), f"Ctrl-D ends it: {end}")


def test_ctrl_c(computer):
    """It ends what is in front, and neither the shell nor what is in the background."""
    with terminal(computer) as t:
        t.wait(prompt())
        t.type("./child wait &\r")
        t.wait("[")
        number = int(t.wait("]").rstrip("]"))
        t.wait("waiting\r\n")
        t.type("./child wait | ./child copy\r")
        t.wait("waiting\r\n")
        check(number not in t.wait_front(2), "only those in front")
        t.type("\x03")
        t.check_next(f"^C\r\n{BACK}{prompt()}")
        t.check_settings()
        check(list_running(computer) == [number], "the one in the background goes on")
        t.type("./child ignore\r")
        t.wait("ignoring\r\n")
        t.wait_front(1)
        t.type("\x03")
        t.check_next(f"^C\r\na stop came\r\n{BACK}result 5\r\n{prompt()}")
        t.type("exit 2\r")
        end = t.shell.wait(soon())
        check(end == Ended("finished", 2), f"the shell: {end}")


def test_spoiled_terminal(computer):
    """The settings, after a program that changed them and crashed."""
    with terminal(computer) as t:
        t.wait(prompt())
        t.type("./child spoil\r")
        t.check_next(f"./child spoil\r\n{BACK}crashed, the log says why\r\n{prompt()}")
        t.check_settings()
        t.type("echo a\r")
        t.check_next(f"echo a\r\na\r\n{BACK}{prompt()}")


def test_stop_in_terminal(computer):
    with terminal(computer) as t:
        t.wait(prompt())
        t.type("./child wait\r")
        t.wait("waiting\r\n")
        t.shell.ask_to_stop()
        end = t.shell.wait(soon())
        check(end == Ended("finished", 0), f"the shell: {end}")
        wait_none_runs(computer)
