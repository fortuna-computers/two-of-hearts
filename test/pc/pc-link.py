#!/usr/bin/env python3
"""The package scripts/pc_link, with real emulators, and with a line whose other side is this script.

BUILD is the folder with the compiled emulator. The emulators' folders are temporary.

With --nano [PORT], instead, the board, which must have the OS (make nano-flash): all that doesn't
need an emulator or a line. The programs are those of make nano-tests."""
import ctypes
import os
import pathlib
import pty
import random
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
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent.parent / "scripts"))
from pc_link import (AT_END, CREATE, EMPTY, END, NEW, READ, WRITE, Crashed, Emulator,  # noqa: E402
                     Ended, InUse, Link, LinkEnded, LinkError, Nano, OtherVersion, Picture, Refused,
                     TimeLimit, make_key)
from pc_link import board_tests, kernel_tests, user_test  # noqa: E402
from pc_link.computer import DEFAULT_PORT  # noqa: E402
from pc_link.library import FIELDS, NUMBERS, TextFunction, library  # noqa: E402
from pc_link.resources import AT_ONCE, _in_order  # noqa: E402
from pc_link.structs import (AnswerStart, IntrospectionPart, IntrospectionRequest,  # noqa: E402
                             find_difference)
from pc_link.values import read_values, write_values  # noqa: E402

BUILD = os.environ.get("BUILD", "build/pc")
EMULATOR = f"{BUILD}/emulator"
PROGRAMS = os.environ.get("PROGRAMS", f"{BUILD}/test/programs")
NANO_PROGRAMS = "build/nano/programs"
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
    computer = Emulator.start(program, folder, ["--no-net-clock", "--no-init", *options], seconds=SOON_S, **others)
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
    computer.type_in_kshell("\x1c")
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
    computer.type_in_kshell("exit\r")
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
        catch(LinkEnded, computer.type_in_kshell, "x")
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
        computer.type_in_kshell("\r")
        computer.type_in_kshell("help\r")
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
        computer.type_in_kshell("\x1c")
        computer.wait_log("kshell> ", seconds=SOON_S, after=before)
        check(computer.kshell("show", SOON_S).count("\n") == len(names), "the parts")
        computer.close_kshell()
        before = len(computer.log)
        computer.type_in_kshell("show\r")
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
        computer.type_in_kshell("help log\r")
        computer.wait_log("shows the kernel's log", SOON_S, before, after_crash=True)
        catch(Crashed, computer.wait_log, "never", SOON_S)
        catch(Crashed, computer.part, "fake")
    check(computer.process.returncode == -signal.SIGABRT, computer.process.returncode)


# ---- The kernel's own tests, and the empty start ----

def start_empty(folder):
    computer = Emulator.start(EMULATOR, folder, ["--no-card", "--no-net-clock", "--no-init"], seconds=SOON_S, empty=True)
    try:
        computer.wait_log("kernel: only the PC link starts", seconds=SOON_S)
    except BaseException:
        computer.close()
        raise
    return computer


def test_file(name):
    return kernel_tests.find_file(f"{BUILD}/tests", name)


def run_kernel_test(computer, name, argument=""):
    kernel_tests.run_test(computer, test_file(name), argument, SOON_S)


def refusal(function, *arguments):
    error = catch(Refused, function, *arguments)
    return error.name, error.said


def check_whole(computer):
    parts = list(computer.parts())
    check({"sound", "network", "fs", "pc-link"} <= {part.name for part in parts}, parts)
    for part in parts:
        check(part.state == "working" and not part.failed, f"{part.name}: {part.state}")


def test_empty_start(folder):
    with start_empty(folder) as computer:
        check([part.name for part in computer.parts()] == ["pc-link"], "nothing else has started")
        kernel_tests.start_rest(computer, SOON_S)
        check_whole(computer)
        check(refusal(kernel_tests.start_rest, computer) == ("ERROR_BAD_REQUEST", "the OS has already started"),
              "start twice")
        programs = computer.kshell("ps", SOON_S)
        check("pc-link" in programs, f"pc-link isn't in /proc: {programs}")
        computer.close_kshell()
    check(computer.process.returncode == 0, f"it ended with {computer.process.returncode}")


def test_restart_empty(folder):
    """Only the next start is an empty one."""
    with Emulator.start(EMULATOR, folder, ["--no-card", "--no-net-clock", "--no-init"], seconds=SOON_S) as computer:
        computer.wait_log("kernel: started", seconds=SOON_S)
        kernel_tests.restart_empty(computer)
        with Emulator.join(folder, seconds=SOON_S) as again:
            check([part.name for part in again.parts()] == ["pc-link"], "it isn't empty")
            run_kernel_test(again, "lock")
            catch(LinkEnded, again.run, "pc-link", "restart", seconds=SOON_S)
        with Emulator.join(folder, seconds=SOON_S) as again:
            check_whole(again)
            check("usage" in again.kshell("restart whole"), "another word")
            again.kshell("restart empty")
        with Emulator.join(folder, seconds=SOON_S) as again:
            check([part.name for part in again.parts()] == ["pc-link"], "it isn't empty after kshell's")
    check(computer.process.returncode == 0, f"it ended with {computer.process.returncode}")


def test_tests(folder):
    with start_empty(folder) as computer:
        check(refusal(kernel_tests.call, computer, "test_run", "") == ("ERROR_BAD_REQUEST", "no test was sent"),
              "none was sent")
        check(refusal(kernel_tests.call, computer, "test_begin", 10, "0123") ==
              ("ERROR_OTHER_VERSION", "the test was built for another kernel"), "of another kernel")
        build, data = kernel_tests.read_test(test_file("lock"))
        for size in 0, -1:
            check(refusal(kernel_tests.call, computer, "test_begin", size, build)[0] == "ERROR_BAD_REQUEST", size)
        check(refusal(kernel_tests.call, computer, "test_begin", 2**50, build)[0] == "ERROR_NO_MEMORY", "too large")
        kernel_tests.call(computer, "test_begin", 10, build)
        for position, piece in (0, b"12345678901"), (10, b"1"), (-1, b"1"), (2**62, b"1"):
            check(refusal(kernel_tests.call, computer, "test_write", position, piece)[0] == "ERROR_BAD_REQUEST",
                  f"past its end: {position}")
        kernel_tests.call(computer, "test_write", 0, b"1234567890")
        name, said = refusal(kernel_tests.call, computer, "test_run", "")
        check(name == "ERROR_BAD_REQUEST" and said, f"not a library: {name}, {said}")
        check(refusal(kernel_tests.call, computer, "test_run", "") == ("ERROR_BAD_REQUEST", "no test was sent"),
              "it was used up")

        check(refusal(run_kernel_test, computer, "fails", "check") == ("ERROR_TEST_FAILED", "see the log"),
              "one that fails")
        computer.wait_log("test/build/fails.c:", seconds=SOON_S)
        run_kernel_test(computer, "lock")
        never = InThread(run_kernel_test, computer, "fails", "never")
        computer.wait_log("waiting for ever", seconds=SOON_S)
        check(refusal(run_kernel_test, computer, "lock") ==
              ("ERROR_BAD_REQUEST", "another test is running"), "two at once")
        check(refusal(kernel_tests.start_rest, computer) ==
              ("ERROR_BAD_REQUEST", "a test has run: restart first"), "start after a test")
        computer.process.terminate()
        check(isinstance(never.result(), LinkEnded), never.result())
        check(computer.process.wait(SOON_S) == 0, "the status at the end")


def test_test_in_whole_os(folder):
    """A test doesn't need an empty start."""
    with Emulator.start(EMULATOR, folder, ["--no-card", "--no-net-clock", "--no-init"], seconds=SOON_S) as computer:
        computer.wait_log("kernel: started", seconds=SOON_S)
        run_kernel_test(computer, "lock")
        check_whole(computer)
    check(computer.process.returncode == 0, f"it ended with {computer.process.returncode}")


def run_tool(folder, *words):
    """Its status and what it wrote. Its emulators have their folders in this one."""
    done = subprocess.run([TOOL, "test", "--program", EMULATOR, *words], capture_output=True,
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
               "FAILED  nobody\n", "no test nobody; they are in ",
               "FAILED  user/nobody\n", "no test user/nobody; they are in ",
               "ok      user/files (2 tests)\n", "RESULT: failed\n"],
           "fails:check", "lock", "fails:crash", "fails:return", "nobody", "user/nobody", "user/files")
    if not os.environ.get("SANITIZE"):  # with it, a busy PC may take the report as complete too soon
        expect(1, ["    crash at test/build/fails.c:"], "fails:crash")
    expect(1, ["FAILED  fails:never\n", "  waiting for ever\n", "got no answer in 5.0 s\n"],
           "--limit", "5", "fails:never")
    left = [path.parent.name for path in pathlib.Path("/proc").glob("[0-9]*/cmdline")
            if folder.encode() in read_or_nothing(path)]
    check(not left, f"emulators that go on: {left}")


USER_TESTS = '''
from pc_link import CREATE, WRITE
from pc_link.user_test import by_name, check, not_threads, on_board, program_file, soon

def start_echo(computer):
    computer.write_file("/tmp/echo.prog", program_file("echo-input"))
    program = computer.start_program("/tmp/echo.prog", pipes=("input", "output"))
    program.input.write(b"from the program")
    return program

def programs(computer):
    with computer.open_database("/proc") as programs:
        return programs.keys()

def test_check(computer):
    start_echo(computer).wait_output("from the", soon())
    computer.open_stream("/dev/log", WRITE).write(b"from the log")
    check(1 == 2, "one is two")

def test_error(computer):
    {}["nothing"]

def test_leaves(computer):
    start_echo(computer)
    computer.write_file("/tmp/ignores.prog", program_file("signals"))
    program = computer.start_program("/tmp/ignores.prog", "i", "0", keep=True)
    computer.wait_log(f"ready {program.number}", soon())
    computer.make_folder("/tmp/folder")
    computer.write_file("/tmp/folder/file", b"left")
    check(len(programs(computer)) == 3, programs(computer))

def test_finds_nothing(computer):
    check(computer.list("/tmp") == [], computer.list("/tmp"))
    check(len(programs(computer)) == 1, programs(computer))

def test_crash(computer):
    computer.run("fake", "crash")

def test_after_crash(computer):
    test_finds_nothing(computer)

@not_threads
def test_not_threads(computer):
    pass

@on_board
def test_on_board(computer):
    pass

@by_name
def test_by_name(computer):
    pass
'''


def test_user_tests(folder):
    """What runs the files of test/user, with files of this test."""
    def write(name, text):
        path = pathlib.Path(folder, name)
        path.write_text(text)
        return path

    os.mkdir(folder)
    user_test.set_kind(user_test.Kind(pathlib.Path(PROGRAMS), SOON_S))
    emulator = user_test.UserEmulator(CRASHER, f"{folder}/two", environment={"TEST_CASE": "computer"})
    good = write("good.py", USER_TESTS)
    results = user_test.run_file(good, emulator.connect)
    problems = {name: problem for name, problem, _ in results}
    names = ["check", "error", "leaves", "finds_nothing", "crash", "after_crash"]
    names += ["not_threads"] * (not os.environ.get("SANITIZE"))
    check(list(problems) == [*names, "on_board", "by_name"], list(problems))
    check({name for name in problems if problems[name]} == {"check", "error", "crash"}, problems)

    line = USER_TESTS.split("\n").index('    check(1 == 2, "one is two")') + 1
    for name, texts in (("check", [f"{good}:{line}: failed: one is two\n", "/tmp/echo.prog, wrote to its output:\n",
                                   "    from the program\n", "the log:\n", "from the log"]),
                        ("error", [f"{good}:", ": failed: KeyError: 'nothing'"]),
                        ("crash", [": failed: the kernel crashed\n", "kernel: CRASH: "])):
        for text in texts:
            check(text in problems[name], f"{name}: no {text!r} in {problems[name]}")
    count, lines = user_test.describe(results)
    check(count == f"3 of {len(results)} tests" and "check:" in lines, f"{count} {lines}")

    only = user_test.run_file(good, emulator.connect, "finds_nothing")
    check([one[:2] for one in only] == [("finds_nothing", None)], only)
    check("has no test nobody; it has: check error" in
          str(catch(LinkError, user_test.run_file, good, emulator.connect, "nobody")), "a name that isn't there")
    for marks in (("on_board",), ("on_board", "by_name")):
        user_test.set_kind(user_test.Kind(pathlib.Path(PROGRAMS), SOON_S, marks))
        ran = tuple(name for name, _, _ in user_test.run_file(good, emulator.connect))
        check(ran == marks, f"for the board ran {ran}, not {marks}")
    user_test.set_kind(user_test.Kind(pathlib.Path(PROGRAMS), SOON_S))
    check(emulator.end() is None, "it ended well")

    for name, text, expected in (("wrong.py", "def test_a(:\n", "SyntaxError"), ("none.py", "", "has no function test_*"),
                                 ("late.py", "a = 1\nb = c\n", "late.py:2: failed: NameError")):
        (test, problem, _), = user_test.run_file(write(name, text), emulator.connect)
        check(test == "file" and expected in problem, problem)
    check(emulator.end() is None, "none was started for them")


def test_board_choice(folder):
    """Which tests the board runs, from a list and a folder of this test."""
    os.mkdir(folder)
    tests = pathlib.Path(folder, "tests.txt")
    tests.write_text("# a comment\nplain a.c\nlock a.c board\nlock:slow a.c not-threads by-name fresh\n"
                     "speed a.c by-hand\ncrash:a a.c board expects=one | two keys=log => one\n")
    for name, text in (("both", "@on_board\ndef test_a(c): pass\n@by_name\ndef test_b(c): pass\ndef test_c(c): pass\n"),
                       ("named", "@by_name\ndef test_a(c): pass\n"), ("plain", "def test_a(c): pass\n"),
                       ("wrong", "def test_a(:\n")):
        pathlib.Path(folder, f"{name}.py").write_text("from pc_link.user_test import by_name, on_board\n" + text)

    def choose(*names):
        kernel, user = board_tests.choose_tests(names)
        return " ".join([*(test.name for test in kernel), *user])

    before = board_tests.LIST, user_test.FOLDER
    board_tests.LIST, user_test.FOLDER = tests, pathlib.Path(folder)
    try:
        for names, expected in (([], "lock crash:a user/both user/wrong"), (["lock"], "lock lock:slow"),
                                (["lock:slow"], "lock:slow"), (["user/"], "user/both user/named user/wrong"),
                                (["user/both:b"], "user/both:b")):
            check(choose(*names) == expected, f"{names}: {choose(*names)}")
        for name in ("plain", "speed", "user/plain", "user/both:c", "user/both:none"):
            check(f"no test of the board starts with {name};" in str(catch(LinkError, choose, name)), name)
        crash = board_tests.choose_tests(["crash"])[0][0]
        check((crash.mark, crash.expects, crash.keys) == ("expects=one | two", ["one", "two"], [("log", "one")]),
              vars(crash))
        check(board_tests.choose_tests(["lock:"])[0][0].mark == "fresh", "the mark after the place")
    finally:
        board_tests.LIST, user_test.FOLDER = before
    slowest = board_tests.describe_slowest([(i / 10, f"t{i}") for i in range(12)])
    check(slowest.startswith("the slowest: t11 1.1 s, t10 1.0 s, ") and slowest.endswith(", t2 0.2 s"), slowest)


def test_pictures(folder):
    """check_picture of the user tests, on a screen that this test draws."""
    os.mkdir(folder)
    user_test.set_kind(user_test.Kind(pathlib.Path(PROGRAMS), SOON_S))
    failed = pathlib.Path(folder, "pictures")
    with start(f"{folder}/two") as computer:
        computer.pictures_folder = failed
        with computer.open_database("/dev/screen/settings") as settings:
            width, height = settings["width"], settings["height"]
        drawn = draw_for_check(computer, width, height)
        check_right_and_wrong(computer, drawn, failed)
        check_stored(computer, drawn, failed, pathlib.Path(folder))
        check_text_picture(computer, failed)
        check_painting_program(computer, width * height)


def draw_for_check(computer, width, height):
    """Color 1 and 2 look the same; 3 doesn't. Returns the Picture."""
    colors = [(0, 0, 0), (0x11, 0x22, 0x33), (0x11, 0x22, 0x33), (0xff, 0, 0xaa)]
    pixels = (bytes([1]) * width * (height // 2)).ljust(width * height, b"\3")
    with computer.open_block("/dev/screen/palette", WRITE) as palette:
        palette.write(0, b"".join((r // 17 << 8 | g // 17 << 4 | b // 17).to_bytes(2, "little")
                                  for r, g, b in colors))
    with computer.open_block("/dev/screen/pixels0", WRITE) as block:
        block.write(0, pixels)
        block.flush()
    return Picture(width, height, pixels, colors)


def changed(picture, *places):
    """With the other of two colors that don't look the same in these places."""
    pixels = bytearray(picture.pixels)
    for place in places:
        pixels[place] = 0 if pixels[place] else 3
    return Picture(picture.width, picture.height, bytes(pixels), picture.colors)


def check_right_and_wrong(computer, drawn, failed):
    user_test.check_picture(computer, drawn)
    size = drawn.width * drawn.height
    # The same to the eye: another order of the palette, and the other of two numbers with one color.
    other_order = drawn.pixels.translate(bytes.maketrans(b"\1\3", b"\0\1"))
    user_test.check_picture(computer, Picture(drawn.width, drawn.height, other_order,
                                              [drawn.colors[1], drawn.colors[3]]))
    user_test.check_picture(computer, Picture(drawn.width, drawn.height, drawn.pixels.replace(b"\1", b"\2"),
                                              drawn.colors))
    left = [entry.name for entry in computer.list("/tmp")]
    check(left == ["check-picture.prog"], f"nothing else is left: {left}")

    for places in ([0], [size - 1], [0, drawn.width + 2, size - 1]):
        error = catch(user_test.CheckFailed, user_test.check_picture, computer, changed(drawn, *places))
        y, x = divmod(places[0], drawn.width)
        check(f"{len(places)} of {size:,} pixels, the first at {x}, {y}: " in str(error), error)
        check(sorted(path.name for path in failed.iterdir()) == ["came.png", "difference.png", "expected.png"],
              list(failed.iterdir()))
        came, expected = Picture.load(failed / "came.png"), Picture.load(failed / "expected.png")
        check(came.seen() == drawn.seen(), "what came")
        check(expected.seen() == changed(drawn, *places).seen(), "what was expected")
        difference = Picture.load(failed / "difference.png")
        red = [place for place, color in enumerate(difference.pixels) if difference.colors[color] == (255, 0, 0)]
        check(red == places, f"the red ones: {red[:10]}")

    small = Picture(8, 8, bytes(64), [(0, 0, 0)])
    error = catch(user_test.CheckFailed, user_test.check_picture, computer, small)
    check(f"the screen has {drawn.width}x{drawn.height}, not 8x8" in str(error), error)
    check(sorted(path.name for path in failed.iterdir()) == ["came.png", "expected.png"], list(failed.iterdir()))


def check_stored(computer, drawn, failed, folder):
    stored, user_test.STORED = user_test.STORED, folder  # only this test reads it in this process
    try:
        drawn.save(folder / "right.png")
        user_test.check_picture(computer, "right")
        error = catch(user_test.CheckFailed, user_test.check_picture, computer, "nobody")
        check("there is no " in str(error) and "nobody.png" in str(error), error)
        check(Picture.load(failed / "came.png").seen() == drawn.seen(), "what came, to be copied")
        (folder / "other.png").write_bytes(b"\x89PNG\r\n\x1a\n" + bytes(20))
        error = catch(ValueError, user_test.check_picture, computer, "other")
        check("other.png" in str(error) and "pc-link.py screenshot" in str(error), error)
    finally:
        user_test.STORED = stored


def check_text_picture(computer, failed):
    computer.change("screen.text_mode", "yes")
    text = computer.screenshot()
    user_test.check_picture(computer, text)
    error = catch(user_test.CheckFailed, user_test.check_picture, computer, changed(text, 5))
    check("1 of " in str(error) and "at 5, 0: " in str(error), error)
    computer.change("screen.text_mode", "no")


def check_painting_program(computer, size):
    """What is saved is what was compared, also when the screen changes all the time."""
    computer.write_file("/tmp/swap-pictures.prog", pathlib.Path(PROGRAMS, "swap-pictures.prog").read_bytes())
    painter = computer.start_program("/tmp/swap-pictures.prog", pipes=("output",))
    painter.wait_output("ready\n", SOON_S)
    with computer.open_database("/dev/screen/settings") as settings:
        width, height = settings["width"], settings["height"]
    program = computer.start_program("/tmp/check-picture.prog", str(width), str(height), "0", pipes=("output",))
    word, found = program.wait_output("\n", SOON_S).split()
    saved = Picture.from_block(width, height, computer.read_file("/tmp/screenshot"))
    check(word == "different" and zlib.crc32(saved.seen()) == int(found, 16), f"{word} {found}")
    painter.ask_to_stop()
    check(painter.wait(SOON_S) == ("finished", 0) and len(saved.pixels) == size, "the painter ends")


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
        emulator = subprocess.Popen([EMULATOR, "--dir", folder, "--no-card", "--no-net-clock", "--no-init"],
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
    link.type_in_kshell("x")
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


# ---- Files, databases and programs ----

def refused(name, function, *arguments, **options):
    """Checks that the kernel answers with this error, and returns it."""
    error = catch(Refused, function, *arguments, **options)
    check(error.name == name, f"{error.name} and not {name}: {error}")
    return error


def test_files(computer, folder):
    here = f"{folder}/files é~"
    computer.make_folder(here)
    check(computer.list(here) == [], "an empty folder")
    check("files é~: already exists" in str(refused("ERROR_FILE_EXISTS", computer.make_folder, here)),
          "the error says the path")
    sizes = (0, 1, 4096, 4097, 1024 * 1024)
    for size in sizes:
        data = random.randbytes(size)
        path = f"{here}/{size} of ~ é"
        computer.write_file(path, data)
        check(computer.read_file(path) == data, f"{size} bytes")
    entries = sorted(computer.list(here), key=lambda entry: entry.size)
    check([(entry.name, entry.type, entry.size) for entry in entries] ==
          [(f"{size} of ~ é", "file", size) for size in sizes], entries)
    check(all(entry.executable is False and entry.read_only is False and entry.date.endswith("Z")
              for entry in entries), entries)

    check(computer.entry(f"{here}/{sizes[-1]} of ~ é") == entries[-1], "one alone")
    refused("ERROR_FILE_NOT_FOUND", computer.entry, f"{here}/none")

    one, two = f"{here}/one", f"{here}/two"
    computer.write_file(one, b"a longer text")
    computer.write_file(one, b"short")
    check(computer.read_file(one) == b"short", "nothing of the old one stays")
    computer.copy_file(one, two)
    refused("ERROR_FILE_EXISTS", computer.copy_file, one, two)
    computer.write_file(one, b"new")
    computer.copy_file(one, two, replace=True)
    check(computer.read_file(two) == b"new", "replaced")
    computer.move_file(two, f"{here}/three")
    check("two" in str(refused("ERROR_FILE_NOT_FOUND", computer.read_file, two)), "it was moved")
    check("two" in str(refused("ERROR_NOT_FOUND", computer.remove, two)), "nothing to remove")
    refused("ERROR_FILE_NOT_EMPTY", computer.remove, here)
    for path in ("name", "/", ""):
        catch(ValueError, computer.remove, path)

    with computer.open_block(one, WRITE) as block:
        block.write(AT_END, b"x" * 5000)
        block.write(10000, b"end")
        check(block.size() == 10003, block.size())
        check(block.read(2, 5) == b"wxxxx", "in the middle")
        check(block.read(5000) == b"x" * 3 + bytes(4997) + b"end", "up to the end")
        check(block.read(10001, 5000) == b"nd" and block.read(20000) == b"", "past the end")
        block.resize(3)
    check(computer.read_file(one) == b"new", "resized")
    catch(ValueError, block.read)
    block.close()  # again

    for entry in computer.list(here):
        computer.remove(f"{here}/{entry.name}")
    computer.remove(here)
    check("files é~" not in [entry.name for entry in computer.list(folder)], "removed")


def test_long_folder(computer):
    computer.make_folder("/tmp/long")
    names = [f"file {i:03}" for i in range(100)]
    for name in names:
        computer.write_file(f"/tmp/long/{name}", name.encode() * 2)
    entries = computer.list("/tmp/long")
    check([entry.name for entry in entries] == names, entries)
    check({entry.size for entry in entries} == {16}, entries)
    for name in names:
        computer.remove(f"/tmp/long/{name}")
    computer.remove("/tmp/long")


def test_files_in_threads(computer):
    def use(i):
        data = random.randbytes(100_000 + i)
        for _ in range(2):
            computer.write_file(f"/tmp/thread {i}", data)
            if computer.read_file(f"/tmp/thread {i}") != data:
                return "other data"
        computer.remove(f"/tmp/thread {i}")
        return "ok"

    results = [thread.result() for thread in [InThread(use, i) for i in range(8)]]
    check(results == ["ok"] * 8, results)


def create_stream(computer, name, **options):
    with computer.open_database("/shared", WRITE) as shared:
        shared[name] = {}
        shared[f"{name}/type"] = "stream"
        for option, value in options.items():
            shared[f"{name}/{option}"] = value
    return f"/shared/{name}"


def test_streams(computer):
    path = "/tmp/stream"
    with computer.open_stream(path, WRITE | NEW) as stream:
        stream.write(b"0123456789" * 1000)
        stream.move(3)
        check(stream.read(4) == b"3456", "where it was moved")
        stream.flush()
    refused("ERROR_FILE_EXISTS", computer.open_stream, path, WRITE | NEW)
    with computer.open_stream(path, WRITE | END) as stream:
        stream.write(b"end")
    with computer.open_stream(path) as stream:
        pieces = []
        while data := stream.read():
            pieces.append(data)
        check(b"".join(pieces) == b"0123456789" * 1000 + b"end" and len(pieces) == 3, "to the end")
        check(stream.read() is None, "the end again")
        refused("ERROR_FILE_READ_ONLY", stream.write, b"x")
    computer.remove(path)

    path = create_stream(computer, "messages", message=100)
    with computer.open_stream(path) as reader, computer.open_stream(path, WRITE) as writer:
        begin = time.monotonic()
        check(path in str(catch(TimeLimit, reader.read, seconds=0.3)), "nothing came")
        check(time.monotonic() - begin >= 0.3, "not before its time")
        catch(TimeLimit, reader.read, seconds=0)
        for limit in (SOON_S, None):
            waiting = InThread(reader.read, seconds=limit)
            time.sleep(0.2)
            catch(TimeLimit, reader.read, seconds=0.1)  # the other one is reading
            check(waiting.is_alive(), "it waits")
            writer.write(b"hello")
            check(waiting.result() == b"hello", waiting.result())
        writer.write(b"")
        check(reader.read() == b"", "an empty message isn't the end")

        def fill():
            while True:
                writer.write(b"x" * 100, seconds=0)

        check("0 of 100 bytes" in str(catch(TimeLimit, fill)), "no more room")
        for wrong in (-1, 2**32):
            catch(ValueError, reader.read, seconds=wrong)
    computer.remove(path)


def test_databases(computer):
    path = "/tmp/values.json"
    values = {"text": "é \"~/", "yes": True, "no": False, "whole": -2**63, "decimal": 0.1,
              "nothing": None, "long": "é" * 1900}
    strange = make_key("object", "a/b~", "")
    check(strange == "object/a~1b~0/~2", strange)
    with computer.open_database(path, WRITE | CREATE) as database:
        for key, value in values.items():
            database[key] = value
        database["object"] = {}
        database["object/a~1b~0"] = {}
        database[strange] = 1
        database["list"] = []
        for i in range(3):
            database["list/-"] = i
    with computer.open_database(path, WRITE) as database:
        for key, value in values.items():
            check(database[key] == value and type(database[key]) is type(value), f"{key}: {database[key]!r}")
        check(database.keys() == [*values, "object", "list"], database.keys())
        check(database.keys("object") == ["a/b~"] and database.keys("object/a~1b~0") == [""], "names")
        check([database[f"list/{name}"] for name in database.keys("list")] == [0, 1, 2], "a list")
        check("text" in database and "none" not in database and "list/3" not in database, "in")
        check("'none' of /tmp/values.json" in str(refused("ERROR_NOT_FOUND", lambda: database["none"])),
              "the error says where")
        for wrong in (lambda: database["object"], lambda: database["list"], lambda: database[3],
                      lambda: iter(database), lambda: database.__setitem__("x", [1]),
                      lambda: database.__setitem__("x", b"data")):
            catch(TypeError, wrong)
        for wrong in ("a\0b", "x" * 5000, 2**63):
            catch(ValueError, database.__setitem__, "x", wrong)

        with computer.open_database(path) as other, other.subscribe("text") as changes:
            database["text"] = "new"
            check(other["text"] == values["text"], "not flushed")
            catch(TimeLimit, changes.read, seconds=0.1)
            database.flush()
            check(changes.read(seconds=SOON_S) == b"" and other["text"] == "new", "flushed")
            database["whole"] = 5
            check(database["whole"] == 5, "its own change")
            database.undo()
            check(database["whole"] == -2**63, "undone")
        database.move("yes", "object/yes")
        del database["list"]
    with computer.open_database(path) as database:
        check(database["object/yes"] is True and "yes" not in database and "list" not in database, "saved")

    # An exception: nothing is saved.
    def fail():
        with computer.open_database(path, WRITE) as broken:
            broken["text"] = "wrong"
            raise KeyError("ours")

    check(str(catch(KeyError, fail)) == "'ours'", "the script's own exception")
    with computer.open_database(path) as database:
        check(database["text"] == "new", database["text"])
    computer.remove(path)

    path = "/tmp/values.toml"
    computer.write_file(path, b"a = 1\nlong = \"" + b"y" * 3801 + b"\"\n")
    with computer.open_database(path, WRITE) as database:
        database.set_comment("a", "says why")
        check(database.get_comment("a") == "says why" and database.get_comment("long") == "", "comments")
        for read in (lambda: database["long"], database.keys):
            error = refused("ERROR_BAD_REQUEST", read)
            check("3801 bytes" in str(error) and "as text" in str(error), error)
    check(computer.read_file(path).startswith(b"# says why\na = 1\n"), "as text")
    computer.write_file(path, b"a = 1\nb = = 2\n")
    error = refused("ERROR_BAD_TEXT", computer.open_database, path)
    check(f"{path}: line 2: " in str(error), error)
    computer.remove(path)
    check("isn't a folder" in str(catch(LinkError, computer.list, "/proc/1/info")), "a list of no folder")


def put_program(computer, folder, name):
    path = f"/tmp/{name}.prog"
    computer.write_file(path, pathlib.Path(folder, f"{name}.prog").read_bytes())
    return path


def test_programs(computer, folder):
    """The letters are those of test/programs/signals.c and inherit.c."""
    path = put_program(computer, folder, "signals")
    refused("ERROR_FILE_NOT_FOUND", computer.start_program, "/tmp/none.prog")
    program = computer.start_program(path, "r", "42")
    check(program.wait(SOON_S) == Ended("finished", 42), program.wait(SOON_S))
    check(program.wait(0) == ("finished", 42), "again")
    program.end()
    program.ask_to_stop()

    waiting = computer.start_program(path, "z", "0", folder="/tmp", env={"A": "b c"})
    with computer.open_database(f"/proc/{waiting.number}/info") as info:
        check(info["name"] == "signals" and info["path"] == path and info["parent"] == 1, "its info")
    begin = time.monotonic()
    catch(TimeLimit, waiting.wait, 1.5)
    check(time.monotonic() - begin >= 1.5, "not before its time")
    catch(TimeLimit, waiting.wait, 0)
    waiting.end()
    check(waiting.wait(SOON_S) == ("stopped", None), "by force")

    crash = computer.start_program(path, "c", "50")
    check(crash.wait(None) == ("crash", None), "a crash")

    # What it writes to its output, and shares with us.
    writer = put_program(computer, folder, "inherit")
    with computer.open_stream("/tmp/output", WRITE | CREATE | EMPTY) as output:
        program = computer.start_program(writer, "w", "output", "from it", inherited={"output": output})
        check(program.wait(SOON_S) == ("finished", 0), "it wrote")
        output.write(b", and us")
    check(computer.read_file("/tmp/output") == b"from it, and us", "one position for both")

    before = len(computer.log)
    programs = [computer.start_program(path, "a", "0") for _ in range(20)]
    first, last = InThread(programs[7].wait, SOON_S), InThread(programs[13].wait, SOON_S)
    limit = time.monotonic() + SOON_S
    while sum("ready " in line for line in computer.log[before:]) < 20:
        if time.monotonic() > limit:
            raise AssertionError(computer.log[before:])
        time.sleep(0.01)
    check(first.is_alive() and last.is_alive(), "they wait")
    programs[13].ask_to_stop()
    check(last.result() == ("finished", 0), last.result())
    check(first.is_alive(), "the other one waits")
    for program in random.sample(programs, 20):
        program.ask_to_stop()
    check(first.result() == ("finished", 0), first.result())
    ends = [program.wait(SOON_S) for program in random.sample(programs, 20)]
    check(ends == [("finished", 0)] * 20, ends)
    for name in ("signals.prog", "inherit.prog", "output"):
        computer.remove(f"/tmp/{name}")


def test_pipes(computer, folder):
    echo, inherit = (put_program(computer, folder, name) for name in ("echo-input", "inherit"))
    program = computer.start_program(echo, pipes=("input", "output", "error"))
    check(computer.list(f"/proc/{computer.own_number()}/shared") == [], "their names are gone")
    data = random.randbytes(1024 * 1024)

    def write():
        program.input.write(data)
        program.input.close()

    writer, pieces = InThread(write), []
    while piece := program.output.read(seconds=SOON_S):
        pieces.append(piece)
    check(b"".join(pieces) == data, f"{sum(map(len, pieces))} bytes came back")
    check(writer.result() is None, writer.result())
    check(program.error.read(seconds=SOON_S) is None, "nobody has it any more")
    check(program.wait(SOON_S) == ("finished", 3), "its result")

    program = computer.start_program(echo, pipes=("input", "output"))
    check(program.error is None, "only those that were asked for")
    program.input.write(b"one ready\ntwo re")
    check(program.wait_output("ready", SOON_S) == "one ready", "up to the text")
    check("two re" in str(catch(TimeLimit, program.wait_output, "ready", 0.3)), "what it wrote")
    program.input.write("ady é".encode())
    check(program.wait_output("ready", SOON_S) == "\ntwo ready", "nothing is lost after a time limit")
    program.input.close()
    error = catch(LinkError, program.wait_output, "three", SOON_S)
    check("ended with 3 without writing 'three'; it wrote ' é'" in str(error), error)
    catch(ValueError, computer.start_program(echo).wait_output, "x")

    program = computer.start_program(inherit, "c", "output", "before", pipes=["output"])
    error = catch(LinkError, program.wait_output, "after", None)
    check("ended (crash) without writing 'after'; it wrote 'before'" in str(error), error)

    # Our ends are closed when it can't be started, and what it doesn't read is refused.
    refused("ERROR_FILE_NOT_FOUND", computer.start_program, "/tmp/none.prog", pipes=("input", "output"))
    check(computer.list(f"/proc/{computer.own_number()}/shared") == [], "their names are gone")
    program = computer.start_program(inherit, "w", "output", "x", pipes=("input", "output"))
    check(program.wait(SOON_S) == ("finished", 0), "it wrote")
    refused("ERROR_STREAM_NO_READER", program.input.write, b"x")
    for pipes in (["log"], ["output", "output "]):
        catch(ValueError, computer.start_program, echo, pipes=pipes)
    catch(ValueError, computer.start_program, echo, inherited={"output": program.output}, pipes=["output"])
    for path in (echo, inherit):
        computer.remove(path)


def read_all(stream):
    """The messages that wait."""
    messages = []
    try:
        while True:
            messages.append(stream.read(seconds=0).decode())
    except TimeLimit:
        return messages


def expect_messages(events, expected, function, *arguments, **options):
    function(*arguments, **options)
    found = read_all(events)
    check(found == expected, f"{arguments}: {found}, expected {expected}")


def test_input(computer, folder):
    check("nobody began to read the keyboard" in
          str(catch(TimeLimit, computer.wait_keyboard_reader, seconds=0.2)), "no reader")
    computer.type("dropped")
    computer.click(1, 2)
    with computer.open_stream("/dev/keyboard/events") as events:
        test_typing(computer, events)
        test_keys(computer, events)
        test_long_text(computer, events)
    with computer.open_stream("/dev/mouse/events") as events:
        test_mouse(computer, events)
    test_input_left(computer, folder)


def test_typing(computer, events):
    computer.wait_keyboard_reader(SOON_S)
    for text, expected in (
            ("", []),
            ("Olá!\n", ["LS+s", "O+s O", "O-s O", "LS-", "L+ l", "L- l", "Á+ á", "Á- á", "!+ !", "!- !",
                        "EN+", "EN-"]),
            ("éç+- \t", ["É+ é", "É- é", "Ç+ ç", "Ç- ç", "++ +", "+- +", "-+ -", "-- -", "SP+  ", "SP-  ",
                         "TB+", "TB-"]),
            ("Ç÷×ßÿ€", ["LS+s", "Ç+s Ç", "Ç-s Ç", "LS-", "÷+ ÷", "÷- ÷", "×+ ×", "×- ×", "ß+ ß", "ß- ß",
                        "ÿ+ ÿ", "ÿ- ÿ", "€+ €", "€- €"])):
        expect_messages(events, expected, computer.type, text)


def test_keys(computer, events):
    for key, expected in (
            ("c+C", ["LC+c", "C+c", "C-c", "LC-"]),
            ("sc+T", ["LC+c", "LS+sc", "T+sc", "T-sc", "LS-c", "LC-"]),
            ("a+F4", ["LA+a", "F4+a", "F4-a", "LA-"]),
            ("LW", ["LW+w", "LW-"]),
            ("c++", ["LC+c", "++c", "+-c", "LC-"]),
            ("+", ["++ +", "+- +"]),
            ("A", ["A+ a", "A- a"]),
            ("s+A", ["LS+s", "A+s A", "A-s A", "LS-"]),
            ("s+1", ["LS+s", "1+s", "1-s", "LS-"]),  # it isn't known what this types
            ("EN", ["EN+", "EN-"])):
        expect_messages(events, expected, computer.press, key)

    expect_messages(events, ["LS+s"], computer.hold, "LS")
    expect_messages(events, ["O+s O", "O-s O"], computer.type, "O")
    expect_messages(events, ["A+s A"], computer.hold, "A")
    expect_messages(events, ["LS-"], computer.release, "LS")
    expect_messages(events, ["A- A"], computer.release, "A")
    expect_messages(events, ["RC+c"], computer.hold, "RC")
    expect_messages(events, ["C+c", "C-c"], computer.press, "c+C")
    expect_messages(events, ["RC-"], computer.release, "RC")

    for wrong in ("XX", "", "c+", "x+A"):
        error = refused("ERROR_BAD_REQUEST", computer.press, wrong)
        check(f"/dev/keyboard/events: '{wrong}+': " in str(error), error)
    check(read_all(events) == [], "nothing of them")
    refused("ERROR_BAD_REQUEST", computer.press, "c+XX")
    check((found := read_all(events)) == ["LC+c", "LC-"], f"Ctrl isn't left held: {found}")
    refused("ERROR_BAD_REQUEST", computer.type, "a\0")
    check(read_all(events) == ["A+ a", "A- a"], "up to the wrong one")


def test_long_text(computer, events):
    """Longer than the queue: the one who types waits for the reader."""
    typing, messages = InThread(computer.type, "x" * 200), []
    while len(messages) < 400:
        messages.append(events.read(seconds=SOON_S).decode())
    check(typing.result() is None and messages == ["X+ x", "X- x"] * 200, "a long text")


def test_mouse(computer, events):
    computer.wait_mouse_reader(SOON_S)
    expect_messages(events, ["@412 230"], computer.move_mouse, 412, 230)
    expect_messages(events, ["@412 230", "r+", "r-"], computer.click, 412, 230, button="r")
    expect_messages(events, ["l+", "l-"], computer.click)
    expect_messages(events, ["@10 10", "l+", "@200 50", "l-"], computer.drag, (10, 10), (200, 50))
    expect_messages(events, ["w-"] * 3, computer.wheel, -3)
    expect_messages(events, ["w+"] * 2, computer.wheel, 2)
    expect_messages(events, [], computer.wheel, 0)
    expect_messages(events, ["m+"], computer.hold_button, "m")
    expect_messages(events, ["m-"], computer.release_button, "m")
    refused("ERROR_BAD_REQUEST", computer.click, -1, 5)
    refused("ERROR_BAD_REQUEST", computer.click, button="x")
    catch(ValueError, computer.click, button="w")
    catch(ValueError, computer.click, 5)
    check(read_all(events) == [], "nothing of them")
    refused("ERROR_BAD_REQUEST", computer.drag, (1, 1), (-1, 1))
    check((found := read_all(events)) == ["@1 1", "l+", "l-"], f"the button isn't left held: {found}")


def test_input_left(computer, folder):
    """What is held is released when the streams close, as at the end of the script. A program reads: a
    reader of this script would close too."""
    echo, path, expected = put_program(computer, folder, "echo-input"), "/tmp/keys", b"LC+cX+cX-LC-"
    with computer.open_stream("/dev/keyboard/events") as events, \
            computer.open_stream(path, WRITE | CREATE | EMPTY) as output:
        program = computer.start_program(echo, inherited={"input": events, "output": output})
    computer.wait_keyboard_reader(SOON_S)
    computer.hold("LC")
    computer.hold("X")
    computer.close_resources()
    limit = time.monotonic() + SOON_S
    while (found := computer.read_file(path)) != expected and time.monotonic() < limit:
        time.sleep(0.05)
    check(found == expected, found)
    program.end()
    program.wait(SOON_S)
    computer.remove(path)
    computer.remove(echo)


def test_lost_end(computer):
    """The signals of pc-link are full when a program ends, since nobody waited."""
    path = put_program(computer, PROGRAMS, "signals")
    program = computer.start_program(path, "z", "0")
    with computer.open_stream("/proc/1/signals", WRITE) as signals:
        def fill():
            while True:
                signals.write(f"ended {program.number} 0".encode().ljust(64), seconds=0)

        catch(TimeLimit, fill)  # and none of them is from the kernel
    program.end()
    computer.wait_log("its signals are full", seconds=SOON_S)
    check(program.wait(SOON_S) == ("unknown", None), program.wait(SOON_S))
    program = computer.start_program(path, "r", "1")
    check(program.wait(SOON_S) == ("finished", 1), "the next one is heard")


def test_interrupted(folder):
    """Ctrl-C while a script waits, which needs a program of its own: it comes to the main thread."""
    script = """import os, signal, sys, threading; sys.path.insert(0, sys.argv[1])
from pc_link import Emulator
signal.signal(signal.SIGINT, signal.default_int_handler)  # test/run.sh starts all with it ignored
def interrupted(wait):
    threading.Timer(0.5, os.kill, (os.getpid(), signal.SIGINT)).start()
    try:
        wait()
    except KeyboardInterrupt:
        return True
with Emulator.join(sys.argv[2], seconds=60) as computer:
    program = computer.start_program('/tmp/signals.prog', 'z', '0')
    assert interrupted(lambda: computer.link.call('res_wait', [], [], 0xffffffff))
    assert interrupted(lambda: program.wait(None))
    program.end()
    assert program.wait(60) == ('stopped', None)
    print('ok')
"""
    done = subprocess.run([sys.executable, "-c", script, sys.path[0], folder], capture_output=True,
                          text=True, timeout=SOON_S)
    check(done.stdout == "ok\n", done.stdout + done.stderr)


def running(computer):
    with computer.open_database("/proc") as programs:
        return [name for name in programs.keys() if name != "1"]


def wait_nothing_runs(computer):
    limit = time.monotonic() + SOON_S
    while running(computer) and time.monotonic() < limit:
        time.sleep(0.05)
    check(not running(computer), running(computer))


def test_leaving(folder):
    """What a script leaves open or running, at a normal end, an exception, and kill -9."""
    path = "/tmp/left.toml"

    def leave(value, error=None):
        with Emulator.join(folder, seconds=SOON_S) as computer:
            computer.open_database(path, WRITE | CREATE)["value"] = value
            computer.open_stream("/dev/log")
            computer.start_program("/tmp/signals.prog", "a", "0")
            if error:
                raise error

    def read_value():
        with Emulator.join(folder, seconds=SOON_S) as computer:
            wait_nothing_runs(computer)
            with computer.open_database(path) as database:
                return database["value"]

    leave(1)
    check(read_value() == 1, "saved")
    catch(KeyError, leave, 2, KeyError())
    check(read_value() == 1, "not after an exception")

    # Kshell was opened by the script, and closes so that the database can be saved.
    with Emulator.join(folder, seconds=SOON_S) as computer:
        computer.open_database(path, WRITE)["value"] = 3
        computer.kshell("show", SOON_S)
    check(read_value() == 3, "saved after kshell")

    script = ("import sys, time; sys.path.insert(0, sys.argv[1])\n"
              "from pc_link import *\n"
              "computer = Emulator.join(sys.argv[2], seconds=60)\n"
              "computer.open_database('/tmp/left.toml', WRITE)['value'] = 4\n"
              "computer.start_program('/tmp/signals.prog', 'z', '0')\n"
              "computer.start_program('/tmp/signals.prog', 'z', '0', keep=True)\n"
              "print('started', flush=True); time.sleep(1000)\n")
    killed = subprocess.Popen([sys.executable, "-c", script, sys.path[0], folder],
                              stdout=subprocess.PIPE)
    try:
        check(killed.stdout.readline() == b"started\n", "it started")
    finally:
        killed.kill()
        killed.wait()
        killed.stdout.close()
    with Emulator.join(folder, seconds=SOON_S) as computer:
        limit = time.monotonic() + SOON_S
        while len(running(computer)) > 1 and time.monotonic() < limit:
            time.sleep(0.05)
        kept = running(computer)
        check(len(kept) == 1, f"only the one to keep: {kept}")
        for number in kept:
            computer.remove(f"/proc/{number}")
        with computer.open_database(path) as database:
            check(database["value"] == 3, "not after kill -9")


def test_lost_database(folder):
    """The computer goes away with changes that weren't saved: the script hears of it."""
    def leave(how):
        with start(folder) as computer:
            computer.open_stream("/dev/log")
            if how != READ:
                computer.open_database("/tmp/x.toml", how)["value"] = 1
            computer.process.kill()
            computer.process.wait()

    leave(READ)
    catch(LinkEnded, leave, WRITE | CREATE)


def test_resources(folder):
    with start(folder, options=()) as computer:
        computer.wait_log("fs: sd: mounted", seconds=SOON_S)
        test_files(computer, "/tmp")
        test_files(computer, "/sd")
        test_long_folder(computer)
        test_files_in_threads(computer)
        test_streams(computer)
        test_databases(computer)
        test_programs(computer, PROGRAMS)
        test_pipes(computer, PROGRAMS)
        test_input(computer, PROGRAMS)
        test_lost_end(computer)
        check(computer.link.missed == 0, "nothing was lost")
        computer.link.close()  # the others join it
        test_interrupted(folder)
        test_leaving(folder)


def test_full_card(folder):
    card = f"{folder}.img"
    with open(card, "wb") as file:
        file.truncate(1024 * 1024)
    subprocess.run(["mkfs.fat", card], check=True, stdout=subprocess.DEVNULL,
                   env={**os.environ, "PATH": f"{os.environ['PATH']}:/usr/sbin:/sbin"})
    with start(folder, options=("--card", card)) as computer:
        computer.wait_log("fs: sd: mounted", seconds=SOON_S)
        error = refused("ERROR_FILE_NO_SPACE", computer.write_file, "/sd/large", bytes(2 * 1024 * 1024))
        check("/sd/large" in str(error), error)
        computer.remove("/sd/large")
        computer.write_file("/sd/small", b"it goes on")
        check(computer.read_file("/sd/small") == b"it goes on", "after the error")


def test_values():
    letters, values = "ndtbNT", (-2, 0.5, "é", b"\0\xff", [1, -2**63], ["", "ab"])
    data = write_values(letters, values)
    check(data[:19] == b"\xfe" + b"\xff" * 7 + bytes(6) + b"\xe0\x3f" + b"\x02\0\0", data)
    check(read_values(letters, data) == values, read_values(letters, data))
    check(read_values("", b"") == () and write_values("n", [True]) == b"\1" + bytes(7), "small ones")
    for wrong in (data[:-1], data + b"\0", b""):
        catch(ValueError, read_values, letters, wrong)
    for letters, values in (("n", [2**63]), ("n", [-2**63 - 1]), ("t", ["a\0b"])):
        catch(ValueError, write_values, letters, values)
    for letters, values in (("n", ["1"]), ("n", [1.5]), ("t", [b"a"]), ("b", ["a"]), ("b", [5]), ("T", ["ab"]),
                            ("n", []), ("n", [1, 2])):
        catch(TypeError, write_values, letters, values)


def test_calls():
    """A computer that never answers."""
    link, board = make_line(answers=False)
    link.open(seconds=SOON_S)
    catch(ValueError, link.call, "exit", 0)
    catch(ValueError, link.call, "db_set", 1, "key", 4, 0, 0.0, "x" * 5000)
    error = catch(TimeLimit, link.call, "stream_open", "/tmp/a", 0, 0, seconds=0.2)
    check("stream_open /tmp/a got no answer in 0.2 s" in str(error), error)
    pending = link.begin("block_size", 1, seconds=0.2)
    for _ in range(2):
        catch(TimeLimit, pending.wait)
    for limit, seconds in ((1500, 31.5), (NUMBERS["FOREVER"], None)):
        check(link._usual_limit("stream_read", (1, 5, limit)) == seconds, f"the limit of {limit}")
    check(link._usual_limit("block_read", (1, 0, 5)) == 30, "one that has no limit of its own")
    forever = InThread(link.call, "stream_read", 1, 5, NUMBERS["FOREVER"])
    time.sleep(0.5)
    check(forever.is_alive(), "it waits")
    link.close()
    check(isinstance(forever.result(), LinkEnded), forever.result())
    board.end()


def test_in_order():
    """Of several requests at once, one fails: the others are waited for before the error comes."""
    class Fake:
        def __init__(self, item):
            self.item, self.waited = item, False
            begun.append(self)

        def wait(self):
            self.waited = True
            if self.item == bad:
                raise error
            return self.item

        def forget(self):
            self.waited = False

    begun, bad, error = [], None, None
    check(list(_in_order(Fake, range(50))) == list(range(50)), "all, in order")
    begun, bad, error = [], 20, Refused("ERROR_GONE", "gone", "")
    catch(Refused, list, _in_order(Fake, range(50)))
    check(len(begun) == 20 + AT_ONCE and all(one.waited for one in begun if one.item != bad), len(begun))
    begun, error = [], TimeLimit()
    catch(TimeLimit, list, _in_order(Fake, range(50)))
    check(not any(one.waited for one in begun[20:]), "after a time limit nobody waits")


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
        test_files(board, "/tmp")
        test_files_in_threads(board)
        test_streams(board)
        test_databases(board)
        test_programs(board, NANO_PROGRAMS)
        test_pipes(board, NANO_PROGRAMS)
        test_input(board, NANO_PROGRAMS)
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
               test_empty_start, test_restart_empty, test_tests, test_test_in_whole_os, test_tool, test_user_tests, test_pictures,
               test_terminal,
               test_resources, test_full_card, test_lost_database]
WITHOUT = [test_structs, test_restart_while_paused, test_time_limit, test_crash_on_a_cable,
           test_crashed_before, test_kshell_of_a_crashed_board, test_kshell_late_answers,
           test_kshell_never_answers, test_kshell_ends,
           test_nobody_and_other_version, test_values, test_calls, test_in_order]


def main():
    """All at once: most of them only wait."""
    global failures
    with tempfile.TemporaryDirectory() as tmp:
        os.environ["XDG_RUNTIME_DIR"] = tmp
        tests = {}
        if sys.argv[1:2] == ["--nano"]:
            tests[test_nano] = InThread(guard, test_nano, (sys.argv[2:] or [DEFAULT_PORT])[0])
        else:
            guard(test_board_choice, f"{tmp}/board")  # alone: it changes where user_test looks for tests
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
