#!/usr/bin/env python3
"""The package scripts/pc_link, with real emulators, and with a line whose other side is this script.

BUILD is the folder with the compiled emulator. The emulators' folders are temporary.

With --nano [PORT], instead, the board, which must have the OS (make nano-flash): all that doesn't
need an emulator or a line."""
import ctypes
import os
import pathlib
import pty
import re
import select
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import traceback

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent.parent / "scripts"))
from pc_link import (Crashed, Emulator, InUse, Link, LinkEnded, Nano, OtherVersion,  # noqa: E402
                     Refused, TimeLimit)
from pc_link.computer import DEFAULT_PORT  # noqa: E402
from pc_link.library import FIELDS, NUMBERS, TextFunction, library  # noqa: E402
from pc_link.structs import (AnswerStart, IntrospectionPart, IntrospectionRequest,  # noqa: E402
                             find_difference)

BUILD = os.environ.get("BUILD", "build/pc")
EMULATOR = f"{BUILD}/emulator"
TEST_BUILD = f"{BUILD}/emulator-tests"
TOOL = pathlib.Path(__file__).resolve().parent.parent.parent / "scripts/pc-link.py"
CRASHER = f"{BUILD}/test/pc/pc-link"  # its part "fake" has the actions crash and wait
SOON_S = 60  # only what never comes reaches it: see SOON_US in test.h

failures = 0


def check(condition, what):
    global failures
    if not condition:
        failures += 1
        caller = sys._getframe(1)
        print(f"{caller.f_code.co_filename}:{caller.f_lineno}: failed: {what}", flush=True)


def catch(kind, function, *arguments, **options):
    """The exception of this kind that the call must raise."""
    try:
        result = function(*arguments, **options)
    except kind as error:
        return error
    raise AssertionError(f"no {kind.__name__}, but {result!r}")


class InThread(threading.Thread):
    """A call in another thread; result() is what it returned, or the exception."""

    def __init__(self, function, *arguments, **options):
        super().__init__(daemon=True)
        self._call = lambda: function(*arguments, **options)
        self._result = None
        self.start()

    def run(self):
        try:
            self._result = self._call()
        except Exception as error:
            self._result = error

    def result(self):
        self.join(SOON_S)
        if self.is_alive():
            raise AssertionError("a thread didn't end")
        return self._result


def start(folder, program=EMULATOR, options=("--no-card",), **others):
    computer = Emulator.start(program, folder, options, seconds=SOON_S, **others)
    try:
        computer.wait_log("kernel: started", seconds=SOON_S)
    except BaseException:
        computer.close()
        raise
    return computer


def start_crasher(folder):
    return start(folder, CRASHER, environment={"TEST_CASE": "computer"})


# ---- With one emulator ----

def test_example(computer):
    check("kernel: Two of Hearts " in "\n".join(computer.log), "the log is whole")
    check(computer.change("sound.volume", "40", seconds=SOON_S) == "40", "the new value")
    check(computer.value("sound.volume").text == "40", "the value stays")
    computer.run("sound", "restart", seconds=SOON_S)
    check(computer.part("sound").restarts == 1, "it was restarted")
    size = len(computer.log)
    catch(TimeLimit, computer.wait_log, "kernel: started", seconds=0.1, after=size)


def test_everything(computer, names):
    """names: of some of the parts. Returns how many items all the lists have."""
    items = 0
    parts = list(computer.parts())
    check(names <= {part.name for part in parts}, "the parts")
    for part in parts:
        check(computer.part(part.name).name == part.name, part.name)
        check(part.state == "working" and not part.failed, f"{part.name}: {part.state}")
        for value in computer.values(part.name):
            path = f"{part.name}.{value.field.name}"
            check(computer.value(path).field == value.field, path)
            if value.field.type == NUMBERS["INTROSPECTION_LIST"]:
                for item in computer.items(path):
                    items += 1
                    check(item.count == len(item.fields) and item.fields[0].name, f"{path}: {item}")
        for action in computer.actions(part.name):
            check(computer.action(part.name, action.name) == action, action.name)
            check(len(action.arguments) == action.arguments_count, action.name)
    return items


def test_refused(computer):
    error = catch(Refused, computer.change, "sound.volume", "400")
    check(error.name == "ERROR_BAD_REQUEST" and error.text == "bad request", error.name)
    check("must be a number from 0 to 100" in error.said and str(error) == error.said, error.said)
    for call in (lambda: computer.part("nobody"), lambda: computer.value("sound.nothing"),
                 lambda: list(computer.values("nobody")), lambda: list(computer.actions("nobody")),
                 lambda: list(computer.items("fs.nothing")), lambda: computer.run("sound", "jump")):
        check(catch(Refused, call).name == "ERROR_NOT_FOUND", "a name that doesn't exist")
    for call in (lambda: computer.value("sound"), lambda: computer.part("x" * 32),
                 lambda: computer.part(""), lambda: computer.change("sound.volume", "4" * 64),
                 lambda: computer.run("sound", "restart", *"123456789")):
        catch(ValueError, call)


def test_many_threads(computer):
    def ask():
        return sum(computer.part("fs").name == "fs" for _ in range(100))

    threads = [InThread(ask) for _ in range(20)]
    results = [thread.result() for thread in threads]
    check(results == [100] * 20, results)


def test_idle(computer):
    time.sleep(7)
    check(computer.value("pc-link.connected").text == "yes", "still connected")
    check("PC gone" not in "\n".join(computer.log), "it never left")


def test_kshell(computer):
    before = len(computer.log)
    computer.type("\x1c")
    computer.wait_log("kshell> ", seconds=SOON_S, after=before)
    limit = time.monotonic() + SOON_S
    while not computer.link.paused and time.monotonic() < limit:
        time.sleep(0.01)
    check(computer.link.paused, "paused")
    # Its time is much shorter than the pause.
    waiting = InThread(lambda: computer.link.request(
        NUMBERS["INTROSPECTION_PART"], IntrospectionRequest(part=b"fs"), IntrospectionPart,
        seconds=5))
    time.sleep(6)
    check(waiting.is_alive(), "the request waits")
    computer.type("exit\r")
    answer = waiting.result()
    check(isinstance(answer, IntrospectionPart) and answer.name == b"fs", answer)
    check(not computer.link.paused, "not paused")


def test_one_emulator(folder):
    with start(folder, options=()) as computer:
        test_example(computer)
        computer.wait_log("fs: sd: mounted", seconds=SOON_S)
        check(test_everything(computer, {"sound", "fs", "pc-link"}) > 0, "no list has an item")
        test_refused(computer)
        test_many_threads(computer)
        test_idle(computer)
        test_kshell(computer)
        check(computer.link.missed == 0, "nothing was lost")
    check(computer.process.returncode == 0, f"it ended with {computer.process.returncode}")
    catch(LinkEnded, computer.part, "sound")


# ---- Beginnings and ends ----

def test_in_use(folder):
    script = ("import sys, time; sys.path.insert(0, sys.argv[1])\n"
              "from pc_link import Emulator\n"
              "computer = Emulator.join(sys.argv[2], seconds=60)\n"
              "print('joined', flush=True); time.sleep(1000)\n")
    with start(folder) as computer:
        check(f"process {os.getpid()}: " in str(catch(InUse, Emulator.join, folder)), "ours")
        computer.link.close()
        first = subprocess.Popen([sys.executable, "-c", script, sys.path[0], folder],
                                 stdout=subprocess.PIPE)
        try:
            check(first.stdout.readline() == b"joined\n", "the other one joined")
            error = catch(InUse, Emulator.join, folder)
            check(f"in use by process {first.pid}: " in str(error), error)
        finally:
            first.kill()
            first.wait()
            first.stdout.close()
        with Emulator.join(folder, seconds=SOON_S) as again:
            check(again.part("sound").name == "sound", "after kill -9")
        check(computer.process.poll() is None, "join leaves it running")


def test_killed(folder):
    with start(folder) as computer:
        computer.part("sound")
        waiting = InThread(computer.wait_log, "this never comes", seconds=SOON_S)
        computer.process.kill()
        killed = time.monotonic()
        check(isinstance(waiting.result(), LinkEnded), waiting.result())
        seconds = time.monotonic() - killed
        check(seconds < 1 or os.environ.get("SANITIZE"), f"noticed after {seconds:.1f} s")
        catch(LinkEnded, computer.part, "sound")
        catch(LinkEnded, computer.type, "x")
    check("no emulator is running in" in str(catch(LinkEnded, Emulator.join, folder)), "nobody")


def test_restart(folder):
    def restart(user):
        user.part("sound")
        error = catch(LinkEnded, user.run, "pc-link", "restart", seconds=SOON_S)
        check("said goodbye" in str(error), error)

    with start(folder) as computer:
        restart(computer)
        for _ in range(3):
            with Emulator.join(folder, seconds=SOON_S) as user:
                restart(user)
        with Emulator.join(folder, seconds=SOON_S) as user:
            check(user.part("sound").restarts == 0, "a new computer")
    check(computer.process.returncode == 0, f"it ended with {computer.process.returncode}")


def test_bad_start(folder):
    empty = pathlib.Path(folder + ".img")
    empty.touch()
    for options, reason in (["--unknown"], "unrecognized option"), (["--card", empty], "SD card: the"):
        # It may end before or after the connection.
        error = catch(LinkEnded, start, folder, options=options)
        check(reason in str(error), error)
    with start(folder):
        # Not through the lock, which would refuse it first.
        other = subprocess.run([EMULATOR, "--dir", folder], capture_output=True, text=True)
        check("already in use" in other.stderr, other.stderr)


def test_crash(folder):
    with start_crasher(folder) as computer:
        waiting = InThread(computer.run, "fake", "wait", seconds=SOON_S)
        in_log = InThread(computer.wait_log, "this never comes", seconds=SOON_S)
        while int(computer.value("pc-link.requests").text) < 2:
            time.sleep(0.01)
        errors = [catch(Crashed, computer.run, "fake", "crash", seconds=SOON_S),
                  waiting.result(), in_log.result(), catch(Crashed, computer.part, "sound")]
        for error in errors:
            check(isinstance(error, Crashed), error)
            check("kernel: CRASH: reason 42" in error.report.splitlines()[0], error.report)
            check("called from:" in error.report and "kernel_crash" in error.report, error.report)
        check(computer.process.poll() is None, "it goes on until we leave")
        # Kshell is open.
        computer.type("\r")
        computer.type("help\r")
        limit = time.monotonic() + SOON_S
        while not any("restart" in line for line in computer.log[-40:]):
            if time.monotonic() > limit:
                check(False, computer.log[-40:])
                break
            time.sleep(0.01)
    check(computer.process.returncode == -signal.SIGABRT, computer.process.returncode)


# ---- Commands of kshell ----

def test_kshell_script(folder):
    with start(folder) as computer:
        names = [part.name for part in computer.parts()]
        while len(computer.log) < 120:
            computer.run("sound", "restart", seconds=SOON_S)
        for wrong in ("x" * 256, "show\nshow", "\x1c"):
            catch(ValueError, computer.kshell, wrong)
        check(not computer.link.paused, "nothing was sent for those")

        # Opened by the call.
        before = len(computer.log)
        answer = computer.kshell("show", SOON_S)
        check(sorted(line.split()[0] for line in answer.splitlines()) == sorted(names), answer)
        log = computer.kshell("log", SOON_S)
        lines = log.splitlines()
        check(len(lines) >= 100 and lines == computer.log[:before][-len(lines):], log)
        check(computer.kshell("nonsense", SOON_S) ==
              "nonsense: no such command; help lists them\n", "an unknown one")
        check(computer.link.paused, "it stays open")
        computer.close_kshell()
        check(computer.part("sound").name == "sound", "a request after closing")
        computer.close_kshell()  # again does nothing

        # Opened by somebody else.
        before = len(computer.log)
        computer.type("\x1c")
        computer.wait_log("kshell> ", seconds=SOON_S, after=before)
        check(computer.kshell("show", SOON_S).count("\n") == len(names), "the parts")
        computer.close_kshell()
        before = len(computer.log)
        computer.type("show\r")
        shown = computer.kshell("show", SOON_S).splitlines()
        plain = [re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", line) for line in computer.log[before:]]
        check(all(plain.count(line) == 2 for line in shown), f"{shown} in {plain}")
        check(computer.kshell("exit", SOON_S) == "", "exit")
        check(computer.part("sound").name == "sound", "a request after exit")

        check(computer.kshell("restart", SOON_S) == "", "restart")
        catch(LinkEnded, computer.part, "sound")
        with Emulator.join(folder, seconds=SOON_S) as again:
            check(again.part("sound").restarts == 0, "it restarted")


def test_kshell_after_crash(folder):
    with start_crasher(folder) as computer:
        catch(Crashed, computer.run, "fake", "crash", seconds=SOON_S)
        for _ in range(2):
            check("fake " in computer.kshell("show", SOON_S), "show")
            check("kernel: CRASH: reason 42\n" in computer.kshell("log", SOON_S), "log")
        computer.close_kshell()
        check("fake " in computer.kshell("show", SOON_S), "it stays open")
        before = len(computer.log)
        computer.type("help log\r")
        computer.wait_log("shows the kernel's log", SOON_S, before, after_crash=True)
        catch(Crashed, computer.wait_log, "never", SOON_S)
        catch(Crashed, computer.part, "fake")
    check(computer.process.returncode == -signal.SIGABRT, computer.process.returncode)


# ---- The test build ----

def start_test_build(folder):
    computer = Emulator.start(TEST_BUILD, folder, ["--no-card"], seconds=SOON_S)
    try:
        computer.wait_log("tests: waiting for the PC", seconds=SOON_S)
    except BaseException:
        computer.close()
        raise
    return computer


def act(computer, *words):
    return computer.run("pc-link", *words, seconds=SOON_S)


def refusal(computer, *words):
    error = catch(Refused, act, computer, *words)
    return error.name, error.said


def test_whole_os(folder):
    with start_test_build(folder) as computer:
        check([part.name for part in computer.parts()] == ["pc-link"], "nothing else has started")
        act(computer, "start")
        parts = list(computer.parts())
        check({"sound", "network", "fs", "pc-link"} <= {part.name for part in parts}, parts)
        for part in parts:
            check(part.state == "working" and not part.failed, f"{part.name}: {part.state}")
        check(refusal(computer, "start") == ("ERROR_BAD_REQUEST", "the OS has already started"),
              "start twice")
        programs = computer.kshell("ps", SOON_S)
        check("pc-link" in programs, f"pc-link isn't in /proc: {programs}")
        computer.close_kshell()
    check(computer.process.returncode == 0, f"it ended with {computer.process.returncode}")


def test_tests(folder):
    with start_test_build(folder) as computer:
        check(refusal(computer, "test", "nobody", "") == ("ERROR_BAD_REQUEST", "no test nobody"),
              "an unknown one")
        check(refusal(computer, "test", "fails", "check") == ("ERROR_TEST_FAILED", "see the log"),
              "one that fails")
        computer.wait_log("test/build/fails.c:", seconds=SOON_S)
        act(computer, "test", "lock", "")
        never = InThread(computer.run, "pc-link", "test", "fails", "never", seconds=SOON_S)
        computer.wait_log("waiting for ever", seconds=SOON_S)
        check(refusal(computer, "test", "lock", "") ==
              ("ERROR_BAD_REQUEST", "another test is running"), "two at once")
        check(refusal(computer, "start") ==
              ("ERROR_BAD_REQUEST", "a test has run: restart first"), "start after a test")
        catch(LinkEnded, act, computer, "end")
        check(isinstance(never.result(), LinkEnded), never.result())
        check(computer.process.wait(SOON_S) == 0, "the status of end")


def run_tool(folder, *words):
    """Its status and what it wrote. Its emulators have their folders in this one."""
    done = subprocess.run([TOOL, "test", "--program", TEST_BUILD, *words], capture_output=True,
                          text=True, timeout=SOON_S,
                          env={**os.environ, "TMPDIR": folder})
    return done.returncode, done.stdout


def test_tool(folder):
    """One call after the other, for the PC's memory."""
    def expect(status, texts, *words):
        found, output = run_tool(folder, *words)
        check(found == status, f"{words}: ended with {found}: {output}")
        for text in texts:
            check(text in output, f"{words}: no {text!r} in {output}")

    os.mkdir(folder)
    expect(0, ["ok      lock\nok      queue\nRESULT: ok\n"], "lock", "queue")
    expect(1, ["FAILED  fails:check\n", "failed: 1 + 1 == 3\n", "  the test failed: see the log\n",
               "\nok      lock\n",
               "FAILED  fails:crash\n", "kernel: CRASH: the test asked for it\n",
               "  the kernel crashed\n",
               "FAILED  fails:return\n", "  the test returned without test_end\n",
               "FAILED  nobody\n", "  bad request: no test nobody\nRESULT: failed\n"],
           "fails:check", "lock", "fails:crash", "fails:return", "nobody")
    if not os.environ.get("SANITIZE"):  # with it, a busy PC may take the report as complete too soon
        expect(1, ["run_test at test/build/main.c:"], "fails:crash")
    expect(1, ["FAILED  fails:never\n", "  waiting for ever\n", "got no answer in 5.0 s\n"],
           "--limit", "5", "fails:never")
    left = [path.parent.name for path in pathlib.Path("/proc").glob("[0-9]*/cmdline")
            if folder.encode() in read_or_nothing(path)]
    check(not left, f"emulators that go on: {left}")


def test_terminal(folder):
    """The command kshell without commands: this script is the user, at a terminal."""
    def wait(text):
        nonlocal shown
        limit = time.monotonic() + SOON_S
        while text not in shown:
            if not select.select([user], [], [], max(limit - time.monotonic(), 0))[0]:
                raise AssertionError(f"no {text!r} in {shown!r}")
            shown += os.read(user, 4096)
        shown = shown.partition(text)[2]

    shown = b""
    user, terminal = pty.openpty()
    os.mkdir(folder)
    with open(f"{folder}/output", "wb") as output:
        emulator = subprocess.Popen([EMULATOR, "--dir", folder, "--no-card"],
                                    stdin=subprocess.DEVNULL, stdout=output, stderr=output)
    tool = None
    try:
        Emulator.join(folder, seconds=SOON_S).close()
        tool = subprocess.Popen([TOOL, "--dir", folder, "kshell"], stdin=terminal, stdout=terminal,
                                stderr=terminal)
        wait(b"Ctrl-] leaves")
        check("in use by process" in str(catch(InUse, Emulator.join, folder)), "it has the lock")
        os.write(user, b"\x1c")
        wait(b"kshell> ")
        os.write(user, b"help log\r")
        wait(b"shows the kernel's log")
        os.write(user, b"exit\r")
        wait(b"exit")
        os.write(user, b"\x1d")
        check(tool.wait(SOON_S) == 0, tool.returncode)
        with Emulator.join(folder, seconds=SOON_S) as computer:
            check(computer.part("sound").name == "sound", "kshell closed, and the emulator goes on")
    finally:
        for process in (tool, emulator):
            if process:
                process.kill()
                process.wait()
        os.close(user)
        os.close(terminal)


def read_or_nothing(path):
    try:
        return path.read_bytes()
    except OSError:  # that process has just ended
        return b""


# ---- With a line whose other side is this script ----

class Line:
    def __init__(self, end):
        self._socket = end
        self.fileno, self.read = end.fileno, end.recv
        self.write, self.close = end.sendall, end.close


class Board(threading.Thread):
    """The board's side: answers every request with the operation's zeros, or not at all."""

    def __init__(self, end, answers=True):
        super().__init__(daemon=True)
        self._socket = end
        self._answers = answers
        self._text = TextFunction(lambda *_: None)
        self._connection = library.library_connection_new(NUMBERS["CONNECTION_BOARD"], self._text)
        self._work = []  # calls for the thread, which alone uses the connection
        self._ending = False
        self.received = 0  # bytes
        self._crashed = False  # then it sends no more packets, only what write gives it
        end.settimeout(0.01)
        self.start()

    def do(self, function, *arguments):
        self._work.append((function, arguments))

    def pause(self):
        self.do(library.connection_pause, self._connection)

    def write(self, text):
        self.do(self._socket.sendall, text)

    def crash(self):
        self.do(setattr, self, "_crashed", True)

    def end(self):
        self._ending = True
        self.join()
        self._socket.close()
        library.library_connection_free(self._connection)

    def run(self):
        c = self._connection
        message, size = ctypes.c_void_p(), ctypes.c_size_t()
        while not self._ending:
            try:
                data = self._socket.recv(65536)
            except TimeoutError:
                data = b""
            self.received += len(data)
            now_us = time.monotonic_ns() // 1000
            library.connection_received(c, data, len(data), now_us)
            while library.connection_message(c, ctypes.byref(message), ctypes.byref(size)):
                number = AnswerStart.from_buffer_copy(ctypes.string_at(message, 8)).number
                library.connection_taken(c)
                if self._answers:
                    answer = bytes(AnswerStart(number, 0)) + bytes(IntrospectionPart())
                    library.connection_send(c, answer, len(answer))
            work, self._work = self._work, []
            for function, arguments in work:
                function(*arguments)
            while not self._crashed and (packet_size := library.connection_next(c, ctypes.byref(message), now_us)):
                try:
                    self._socket.sendall(ctypes.string_at(message, packet_size))
                except OSError:
                    return


def ask(link, seconds=SOON_S):
    return link.request(NUMBERS["INTROSPECTION_PART"], IntrospectionRequest(), IntrospectionPart,
                        seconds)


def make_line(**options):
    here, there = socket.socketpair()
    return Link(Line(here)), Board(there, **options)


def test_restart_while_paused():
    link, board = make_line()
    ask(link)
    board.write(b"0.000 kernel: Two of Hearts 1\n")  # not paused: nothing happens
    link.wait_log("Two of Hearts 1", seconds=SOON_S)
    ask(link)
    board.pause()
    waiting = InThread(ask, link)
    while not link.paused:
        time.sleep(0.01)
    board.write(b"0.000 kernel: Two of Hearts 2\n")
    check(isinstance(waiting.result(), LinkEnded), waiting.result())
    check("restarted" in str(waiting.result()), waiting.result())
    link.close()
    board.end()


def test_time_limit():
    link, board = make_line(answers=False)
    link.open(seconds=SOON_S)
    begin = time.monotonic()
    catch(TimeLimit, ask, link, 0.3)
    check(time.monotonic() - begin >= 0.3, "not before its time")
    link.close()
    check("closed the link" in str(catch(LinkEnded, ask, link)), "closed")
    link.close()  # again
    board.end()


def test_crash_on_a_cable():
    """Nothing closes there. The report comes in pieces, and right after half a packet."""
    link, board = make_line()
    ask(link)
    board.crash()
    waiting = InThread(ask, link)
    board.write(b"\0\x05\x01\x02")
    board.write(b"1.000 kernel: CRASH: reason")
    time.sleep(0.2)
    board.write(b" 7\nthread kernel, called from:\n12 34\n")
    error = waiting.result()
    check(isinstance(error, Crashed) and error.report.endswith("kernel: CRASH: reason 7\nthread kernel, called from:\n12 34"),
          repr(error))
    # There only kshell reads, and it would drop a packet.
    before = board.received
    time.sleep(1.5)  # longer than from one sign of life to the next
    link.type("x")
    link.close()
    limit = time.monotonic() + SOON_S
    while board.received == before and time.monotonic() < limit:  # it stops without reading the rest
        time.sleep(0.01)
    board.end()
    check(board.received == before + 1, f"{board.received - before} bytes after the crash")


def test_crashed_before():
    """The first packet opens kshell there, which drops the others."""
    here, there = socket.socketpair()
    link = Link(Line(here), crashed_before="it has crashed")
    waiting = InThread(ask, link)
    there.recv(4096)
    there.sendall(b"\x1b[0mTwo of Hearts 1\n\x1b[31mThe kernel crashed: reason 7")
    error = waiting.result()
    check(isinstance(error, Crashed) and error.report == "it has crashed", repr(error))
    there.settimeout(0.5)
    try:
        there.recv(4096)  # one may have been on its way
        check(not there.recv(4096), "packets go on")
    except TimeoutError:
        pass
    link.close()
    there.close()


class CableKshell(threading.Thread):
    """Kshell on a cable: gives each command to answer(command), which returns the bytes to write.
    A key of Ctrl-\\ is the command "\\x1c"."""

    def __init__(self, end, answer):
        super().__init__(daemon=True)
        self._socket, self._answer = end, answer
        self.commands = []
        self.start()

    def run(self):
        keys = b""
        while more := self._socket.recv(4096):
            keys += more
            while found := re.match(rb"\x1c|\x01([^\r]*)\r", keys):
                keys = keys[found.end():]
                command = "\x1c" if found[1] is None else found[1].decode()
                self.commands.append(command)
                self._socket.sendall(self._answer(command))


def make_answer(command, text=""):
    return f"\r\n\x02{command}\n{text}\x03\n".encode()


def make_kshell(answer, **options):
    here, there = socket.socketpair()
    return Link(Line(here), **options), CableKshell(there, answer)


def test_kshell_of_a_crashed_board():
    """It had crashed before. The first key opens kshell, and is lost."""
    title = b"\x1b[1m\nTwo of Hearts 1, 0:00:01 since the start\n\x1b[31mThe kernel crashed: 7\n"
    log = "1.0 kernel: Two of Hearts 1\n2.0 kernel: CRASH: reason 7\n"
    link, kshell = make_kshell(
        lambda command: title if len(kshell.commands) == 1 else b"" if command == "\x1c" else
        make_answer(command, log if command else ""), crashed_before="it has crashed")
    for _ in range(2):
        check(link.kshell("log", SOON_S) == log, "the log")
    time.sleep(1)  # longer than a crash report takes to be complete
    check(link.kshell("log", SOON_S) == log, "the marks in the log don't count")
    link.close_kshell()
    check("exit" not in kshell.commands, kshell.commands)
    link.close()


def test_kshell_late_answers():
    """All the keys of the opening are answered at once, and then what a stuck command left."""
    opened = []

    def answer(command):
        if command == "\x1c":
            return b""
        if not opened:
            if kshell.commands.count("") < 4:
                return b""
            opened.append(True)
            return b"The programs are paused until exit or run.\n" + 4 * make_answer("")
        return b"" if command == "stuck" else make_answer(command, command + "!\n" if command else "")

    link, kshell = make_kshell(answer)
    check(link.kshell("one", SOON_S) == "one!\n", "not the late ones")
    check("'stuck'" in str(catch(TimeLimit, link.kshell, "stuck", 0.2)), "no answer")
    check(link.kshell("two", SOON_S) == "two!\n", "the next one")
    between = kshell.commands[kshell.commands.index("stuck") + 1:-1]
    # Only what looks for the prompt: Enter, and on a busy PC Ctrl-\ and Enter again.
    check(between[:1] == [""] and set(between) <= {"", "\x1c"}, kshell.commands)
    check(kshell.commands[-1] == "two", kshell.commands)
    link.close_kshell()
    check(kshell.commands[-1] == "exit", kshell.commands)
    link.close()


def test_kshell_never_answers():
    link, kshell = make_kshell(lambda command: b"")
    begin = time.monotonic()
    check("didn't open" in str(catch(TimeLimit, link.kshell, "check", 1)), "no answer")
    check(1 <= time.monotonic() - begin < 5 or os.environ.get("SANITIZE"), "its time")
    check("check" not in kshell.commands, "a c would crash the kernel")
    link.close()


def test_kshell_ends():
    """The kernel crashes during a command, and then restarts from kshell, on a cable."""
    def answer(command):
        if command == "crash":
            return b"\r\x1b[Kkshell> \x1b[0m\x1b[9G1.0 kernel: CRASH: reason 7\nthread x\n"
        if command.strip() == "restart":
            return b"rst:0x1\n0.0 kernel: Two of Hearts 1\n"
        return make_answer(command)

    link, kshell = make_kshell(answer)
    check(link.kshell("show", SOON_S) == "", "it was open")
    error = catch(Crashed, link.kshell, "crash", SOON_S)
    check(error.report == "1.0 kernel: CRASH: reason 7\nthread x", error.report)
    check(link.kshell("show", SOON_S) == "", "after the crash")
    check(link.kshell(" restart ", SOON_S) == "", "restart")
    check("restarted" in str(catch(LinkEnded, link.kshell, "show", SOON_S)), "over")
    link.close_kshell()
    check(kshell.commands[-1] == " restart ", kshell.commands)
    link.close()

    link, kshell = make_kshell(answer)
    check(link.kshell("restart", SOON_S) == "", "without a crash")
    check("restarted" in str(catch(LinkEnded, ask, link)), "over")
    link.close()


def test_nobody_and_other_version():
    here, there = socket.socketpair()
    link = Link(Line(here))
    check("never answered" in str(catch(LinkEnded, ask, link)), "nobody answers")
    link.close()
    there.close()

    # Type 3, REFUSED, with version 9, is made here for the number of the connection in the HELLO.
    here, there = socket.socketpair()
    link = Link(Line(here))
    waiting = InThread(ask, link)
    refuse(there)
    check(isinstance(waiting.result(), OtherVersion), waiting.result())
    check("version 9" in str(waiting.result()), waiting.result())
    link.close()
    there.close()


def refuse(end):
    import zlib

    def from_cobs(piece):
        contents = bytearray()
        while piece:
            count = piece[0]
            contents += piece[1:count] + (b"\0" if count < 255 else b"")
            piece = piece[count:]
        return bytes(contents[:-1])

    hello = from_cobs(end.recv(4096).split(b"\0")[1])
    contents = b"\3" + hello[1:5] + bytes(8) + b"\x09\0\0\0"
    contents += zlib.crc32(contents).to_bytes(4, "little")
    end.sendall(b"\0" + b"".join(bytes([len(group) + 1]) + group
                                 for group in contents.split(b"\0")) + b"\0")


def test_structs():
    check(find_difference(FIELDS) is None, "all match")
    moved = [(struct, field, offset + 4 * (field == "failed"), size)
             for struct, field, offset, size in FIELDS]
    check(str(find_difference(moved)).startswith("IntrospectionPart.failed is at 328 "),
          find_difference(moved))
    without = [row for row in FIELDS if row[1] != "failed"]
    check(find_difference(without) == "IntrospectionPart.failed is only in Python",
          find_difference(without))
    more = [*FIELDS, ("IntrospectionPart", "color", 336, 4)]
    check(find_difference(more) == "IntrospectionPart.color is only in C", find_difference(more))
    larger = [(struct, field, offset, size + (field is None)) for struct, field, offset, size in FIELDS]
    check(find_difference(larger) == "IntrospectionRequest has 589 bytes in C and 588 in Python",
          find_difference(larger))


# ---- The board ----

def test_nano(port):
    with Nano.start(port) as board:
        board.wait_log("kernel: started", seconds=5)
        check("kernel: Two of Hearts " in "\n".join(board.log), "the log is whole")
        test_everything(board, {"fs", "pc-link"})
        check(catch(Refused, board.part, "nobody").name == "ERROR_NOT_FOUND", "no such part")
        check(catch(Refused, board.change, "pc-link.damaged", "1").name != "", "can't be changed")
        test_many_threads(board)
        test_idle(board)
        test_kshell(board)
        names = [part.name for part in board.parts()]
        shown = [line.split()[0] for line in board.kshell("show").splitlines()]
        check(sorted(shown) == sorted(names), shown)
        check("kernel: started\n" in board.kshell("log"), "the log")
        board.close_kshell()
        check(f"process {os.getpid()}: " in str(catch(InUse, Nano.join, port)), "ours")
        for name in ("damaged", "resent", "missed"):
            check(board.value(f"pc-link.{name}").text == "0", f"{name} on the board")
        check(board.link.missed == board.link.resent == 0, "nothing was lost here")
    for _ in range(3):
        with Nano.join(port, seconds=5) as board:
            error = catch(LinkEnded, board.run, "pc-link", "restart")
            check("said goodbye" in str(error), error)
    with Nano.join(port, seconds=5) as board:
        check(int(board.value("pc-link.answered").text) < 10, "it restarted")
    check("no board at" in str(catch(LinkEnded, Nano.join, "/dev/nobody")), "no such port")


WITH_FOLDER = [test_one_emulator, test_in_use, test_killed, test_restart, test_bad_start, test_crash,
               test_kshell_script, test_kshell_after_crash,
               test_whole_os, test_tests, test_tool, test_terminal]
WITHOUT = [test_structs, test_restart_while_paused, test_time_limit, test_crash_on_a_cable,
           test_crashed_before, test_kshell_of_a_crashed_board, test_kshell_late_answers,
           test_kshell_never_answers, test_kshell_ends,
           test_nobody_and_other_version]


def main():
    """All at once: most of them only wait."""
    global failures
    with tempfile.TemporaryDirectory() as tmp:
        os.environ["XDG_RUNTIME_DIR"] = tmp
        tests = {}
        if sys.argv[1:2] == ["--nano"]:
            tests[test_nano] = InThread(guard, test_nano, (sys.argv[2:] or [DEFAULT_PORT])[0])
        else:
            for test in WITH_FOLDER:
                folder = f"{tmp}/{test.__name__}"
                tests[test] = InThread(guard, test, folder)
            for test in WITHOUT:
                tests[test] = InThread(guard, test)
        for test, thread in tests.items():
            thread.join(120)
            if thread.is_alive():
                failures += 1
                print(f"{test.__name__} didn't end")
    print("RESULT: failed" if failures else "RESULT: ok", flush=True)
    sys.stdout.flush()
    os._exit(1 if failures else 0)  # a thread that hangs doesn't keep it


def guard(test, *arguments):
    global failures
    try:
        test(*arguments)
    except BaseException:
        failures += 1
        print(f"{test.__name__}:\n{traceback.format_exc()}", flush=True)


if __name__ == "__main__":
    main()
