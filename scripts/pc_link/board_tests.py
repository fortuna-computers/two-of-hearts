"""The kernel's own tests on the Nano, one after the other, with flashing and resets, then the user tests: the command
test of pc-link.py with --nano. Description: doc/internals/nano.md "Tests"."""
import concurrent.futures
import re
import subprocess
import sys
import time

from . import board_lock, kernel_tests, nano_link, user_test
from .computer import Nano
from .functions import OS_ELF, elf_hash
from .library import ROOT
from .link import (CRASH_MARK, CRASH_QUIET_S, START_MARK, Crashed, LinkEnded, LinkError, Refused,
                   TimeLimit, make_plain)

LIST = ROOT / "test/tests.txt"
BUILD = ROOT / "build/nano/os"
PROGRAMS = ROOT / "build/nano/programs"
FLASH_BAUD = 3000000

START_S = 5  # from a reset until the board answers
TEST_S = 30
USER_SOON_S = 10  # in a user test, only what hangs takes so long
ANSWER_S = 5  # from a line typed in kshell to its answer; a restart takes the longest
BEFORE = "before: "  # of an expected text: it comes before the CRASH line
SILENT_S = 1  # after a crash: a board that restarts writes again sooner
GOES_ON_S = 5  # so much longer, a board that still writes will not stop
RESTARTED = "the board restarted"
OFF_MARK = "kernel: off: "  # the last line of a computer that turns off
OFF_SILENT_S = 3
ALL_S = 300  # Andre's limit for all the tests, resets included. Passing it is only said, at the end
SLOWEST = 10  # so many are named then


class Test:
    """A line of the list."""

    def __init__(self, line):
        self.name, _, *mark = line.split(None, 2)
        mark, _, keys = "".join(mark).partition("keys=")
        # Without a place it is only for the emulator. test/list-tests.py, in the build, finds what is wrong there.
        self.place, _, mark = mark.removeprefix("not-threads").strip().partition(" ")
        self.mark = mark.strip()
        self.keys = [pair.partition(" => ")[::2] for pair in keys.split(" | ")] if keys else []
        self.expects = []
        self.silent = SILENT_S
        if self.mark.startswith("expects="):
            self.expects = self.mark.removeprefix("expects=").split(" | ")
            if found := re.fullmatch(r"silent for (\d+) s", self.expects[-1]):
                self.silent = int(found[1])
                self.expects.pop()
        elif self.mark not in ("", "fresh", "reset", "restarted", "restarts", "turns-off"):
            raise LinkError(f"{LIST}: {self.name}: unknown mark: {self.mark}")


def choose_tests(names):
    """The kernel's, and the names of the user tests: those that start with one of these, or all but those that run only
    by name. A user test's may also be only one of a file, such as user/programs:stuck."""
    lines = LIST.read_text().splitlines()
    tests = [Test(line) for line in lines if line.strip() and not line.startswith("#")]
    tests = [test for test in tests if test.place in (("board", "by-name") if names else ("board",))]
    user_test.set_kind(user_test.Kind(PROGRAMS, USER_SOON_S, ("on_board", "by_name") if names else ("on_board",)))
    user_names = [name for name in user_test.list_names() if user_test.has_tests(name)]
    chosen = [name for name in user_names if not names or name.startswith(tuple(names))]
    for name in names:
        # find says it if there is no such file.
        if user_test.is_name(name) and ":" in name and user_test.has_tests(name):
            chosen.append(name)
        elif not any(one.startswith(name) for one in [*(test.name for test in tests), *user_names]):
            raise LinkError(f"no test of the board starts with {name}; they are those with a mark for it in {LIST} "
                            f"and {user_test.FOLDER}")
    return [test for test in tests if not names or test.name.startswith(tuple(names))], chosen


# ---- The board, just reset ----

def read_hash(board):
    """The first digits of the hash of its program, or "" if it has another kind of program."""
    try:
        found = re.search(r"program ([0-9a-f]+)$", board.wait_log("platform: Nano", START_S))
    except LinkError:
        return ""
    return found[1] if found else ""


def flash(port):
    print("flashing the kernel", flush=True)
    command = [sys.executable, "-m", "esptool", "--chip", "esp32p4", "--port", port,
               "--baud", str(FLASH_BAUD), "--before", "default-reset", "--after", "hard-reset",
               "write-flash", "@flash_args"]
    start = time.monotonic()
    with board_lock.flashing:
        done = subprocess.run(command, cwd=BUILD, capture_output=True, text=True)
    if done.returncode != 0:
        raise LinkError(f"flashing failed (it needs ESP-IDF's Python, as in make nano-test):\n"
                        f"{done.stdout}{done.stderr}")
    print(f"flashed in {time.monotonic() - start:.0f} s", flush=True)


def join_started(port):
    """After a restart that should be an empty one. The log would show another only as a strange failure."""
    board = Nano.join(port, START_S)
    try:
        if len(list(board.parts())) > 1:  # the PC link itself
            raise LinkError("the board started whole, and not only its PC link")
    except BaseException:
        board.close()
        raise
    return board


def join_empty(port, board):
    """Restarts a board that answers, by software, so that only its PC link starts."""
    try:
        kernel_tests.restart_empty(board)
    finally:
        board.close()
    return join_started(port)


def start_board(port):
    """With a reset, for one that may not answer. That start is a normal one, so another follows."""
    board = Nano.start(port)
    try:
        board.link.open(START_S)
    except BaseException:
        board.close()
        raise
    return join_empty(port, board)


def flash_if_needed(port):
    wanted = elf_hash(OS_ELF)
    if not wanted:
        raise LinkError(f"{OS_ELF} doesn't exist: run make nano-tests first")
    with Nano.start(port) as board:
        found = read_hash(board)
    if found and wanted.startswith(found):
        return
    flash(port)
    with Nano.start(port) as board:
        found = read_hash(board)
    if not found or not wanted.startswith(found):
        raise LinkError(f"after flashing, the board has another program: {found or 'unknown'}")


# ---- One test ----

def send_test(board, name):
    """Links it for the address where the board will run it, and sends it."""
    source = kernel_tests.find_source(name)
    size = nano_link.link(source)[1]

    def make(address):
        data, _, linked = nano_link.link(source, address)
        board.functions.tests.append((address, address + size, linked))
        return data

    kernel_tests.send_test(board, name, elf_hash(OS_ELF), size, make)


def read_output(board, first):
    """What the board wrote from this line of the log on, with the names of the functions."""
    lines = []
    for line in board.log[first:]:
        lines += [board.functions.name_place(make_plain(line)), *board.functions.explain(line)]
    return lines


def wait_silence(board, seconds):
    """After a crash. False if the board goes on writing."""
    count = len(board.log)
    since = time.monotonic() - CRASH_QUIET_S  # the link has already waited for this
    limit = since + seconds + GOES_ON_S
    while (now := time.monotonic()) < since + seconds:
        if now >= limit:
            return False
        time.sleep(0.02)
        if len(board.log) != count:
            count, since = len(board.log), time.monotonic()
    return True


def judge_crash(board, test, first):
    """Returns why the crash isn't what the test expects, or None."""
    if not test.expects:
        return "crashed"
    silent = wait_silence(board, test.silent)
    output = read_output(board, first)
    start = next(i for i, line in enumerate(output) if CRASH_MARK in line)
    before, crash, after = "\n".join(output[:start]), output[start], "\n".join(output[start + 1:])
    if START_MARK in after:
        return "the board restarted after the crash"
    if not silent:
        return "the board went on after the crash"
    missing = [text for text in test.expects[:1] if text not in crash]
    missing += [text for text in test.expects[1:]
                if text.removeprefix(BEFORE) not in (before if text.startswith(BEFORE) else after)]
    return f"without: {', '.join(missing)}" if missing else None


def type_keys(board, test, first):
    """Types the test's keys in kshell. Returns why an answer didn't come, or None."""
    def wait(text, after):
        board.wait_log(text, ANSWER_S, after, after_crash=bool(test.expects))

    if test.expects:
        first = len(board.log)
        board.type_in_kshell("\r")  # any key opens it after a crash
    for keys, answer in test.keys:
        try:
            wanted = "kshell> "
            wait(wanted, first)
            line = len(board.log)  # the prompt's, not complete yet
            board.type_in_kshell(keys + "\r")
            wanted = answer
            wait(wanted, line)
        except TimeLimit:
            return f"kshell: {keys}: no {wanted!r}"
        first = line + 1
    return None


def explain_end(board, error, first):
    if any(START_MARK in line for line in board.log[first:]):
        return RESTARTED
    return str(error)


def judge_off(board, first):
    """Returns why the board didn't turn off and stay so, or None."""
    try:
        board.wait_log(OFF_MARK, TEST_S, first)
    except Crashed:
        return "crashed"
    except TimeLimit:
        return "it didn't turn off"
    except LinkEnded as error:
        return explain_end(board, error, first)
    silent = wait_silence(board, OFF_SILENT_S + CRASH_QUIET_S)
    after = "\n".join(board.log[first:])
    if START_MARK in after:
        return RESTARTED
    if CRASH_MARK in after:
        return "crashed"
    return None if silent else "the board went on"


class Result:
    def __init__(self, problem, answered=False, refused=False, restarted=False, crashed=False):
        self.problem = problem  # or None
        self.crashed = crashed  # so only kshell is left there
        self.answered = answered  # the board is ready for another test
        self.refused = refused  # the test didn't even begin
        self.restarted = restarted  # by the test, as it should


def start_test(board, name, seconds=None):
    """Runs the one that was sent, and waits for its end."""
    kernel_tests.call(board, "test_run", name.partition(":")[2], seconds=seconds)


def run_test(pool, board, test, first):
    """first: the line of the log where it begins."""
    try:
        send_test(board, test.name)
    except (Refused, TimeLimit) as error:
        return Result(f"sending it: {error}", refused=True)
    # In another thread: while kshell is open the answer waits, and so would this one.
    running = pool.submit(start_test, board, test.name, TEST_S)
    if test.mark == "turns-off":
        return Result(judge_off(board, first))
    try:
        if test.keys and not test.expects:
            return Result(type_keys(board, test, first))  # the last answer is the test's result
        running.result(TEST_S)
        if test.mark == "restarts":
            return Result("it didn't restart", answered=True)
        return Result("it didn't crash" if test.expects else None, answered=True)
    except Refused as error:
        if error.name == "ERROR_TEST_FAILED":
            return Result("failed", answered=True)
        return Result(f"{error.text}: {error.said}" if error.said else error.text, refused=True)
    except Crashed:
        return Result(judge_crash(board, test, first) or type_keys(board, test, first), crashed=True)
    except (TimeLimit, TimeoutError):  # the second one also counts the time that kshell is open
        return Result("no result in time")
    except LinkEnded as error:
        problem = explain_end(board, error, first)
        if test.mark == "restarts" and problem == RESTARTED:
            return Result(None, restarted=True)
        return Result(problem)


# ---- All of them ----

class Battery:
    """The board during the tests."""

    def __init__(self, port):
        self.port = port
        self.board = None  # when it needs a reset
        self.fresh = False  # only its PC link has started, and no test has run
        self.whole = False  # the OS started: not the place for a test
        self.pool = concurrent.futures.ThreadPoolExecutor(1)

    def drop(self):
        """Whoever still waits for an answer gets an exception."""
        if self.board:
            self.board.close()
        self.board = None

    def close(self):
        self.drop()
        self.pool.shutdown()

    def reset(self):
        self.drop()
        try:
            self.board = start_board(self.port)
            self.whole = False
        except LinkError as error:
            raise LinkError(f"stopped: after a reset: {error}") from error
        self.fresh = True

    def restart(self):
        """By software, which keeps what a reset erases, and takes less time."""
        try:
            self.board = join_empty(self.port, self.board)
            self.whole = False
        except LinkError as error:
            self.board = None
            raise LinkError(f"stopped: after a restart: {error}") from error
        self.fresh = True

    def restart_crashed(self):
        """With kshell, which saves the time of a normal start. If it doesn't answer, the next test resets."""
        board, self.board = self.board, None
        try:
            board.kshell("restart empty", ANSWER_S)
            board.close()
            self.board = join_started(self.port)
            self.whole = False
            self.fresh = True
        except LinkError:
            board.close()

    def join(self):
        """After a test restarted it, so that start was a normal one."""
        self.drop()
        try:
            self.board = Nano.join(self.port, START_S)
        except LinkError as error:
            raise LinkError(f"stopped: after a restart: {error}") from error
        self.fresh = False
        self.whole = True

    def run(self, test):
        """Returns what went wrong, or None, and what the board wrote."""
        if not self.board or test.mark == "reset":
            self.reset()
        elif self.whole or test.mark == "restarted" or (not self.fresh and
                                               (test.mark in ("fresh", "restarts", "turns-off") or test.keys)):
            self.restart()
        while True:
            first = len(self.board.log)
            result = run_test(self.pool, self.board, test, first)
            if not result.refused or self.fresh:
                break
            self.reset()  # after a test that called parts_crashed no action runs
        self.fresh = False
        output = read_output(self.board, first) if result.problem else []
        if result.restarted:
            self.join()
        elif result.crashed:
            self.restart_crashed()
        elif not result.answered:
            self.drop()
        return result.problem, output


def show_result(name, note, failed, lines):
    print(f"{'FAILED' if failed else 'ok    '}  {name} ({note})")
    for line in lines:
        print(f"        {line}")
    sys.stdout.flush()


def run_kernel_tests(port, tests):
    """Returns how many failed, and the seconds and the name of each."""
    battery = Battery(port)
    failed, times = 0, []
    try:
        for test in tests:
            start = time.monotonic()
            problem, output = battery.run(test)
            times.append((time.monotonic() - start, test.name))
            seconds = f"{times[-1][0]:.1f} s"
            failed += bool(problem)
            show_result(test.name, f"{problem}, {seconds}" if problem else seconds, problem, output)
    finally:
        battery.close()
    return failed, times


def run_user_tests(port, names):
    """In one normal start, which the first one causes. Returns how many files failed, and the seconds and the name of
    each test in them."""
    board = user_test.UserBoard(port)
    failed, times = 0, []
    for name in names:
        start = time.monotonic()
        path, only = user_test.find(name)
        results = user_test.run_file(path, board.connect, only)
        times += [(seconds, f"{name.partition(':')[0]}:{one}") for one, _, seconds in results]
        count, lines = user_test.describe(results)
        failed += bool(lines)
        show_result(name, f"{count}, {time.monotonic() - start:.1f} s", lines, lines)
    return failed, times


def describe_slowest(times):
    slowest = sorted(times, reverse=True)[:SLOWEST]
    return "the slowest: " + ", ".join(f"{name} {seconds:.1f} s" for seconds, name in slowest)


def run_tests(port, names):
    """Flashes the kernel first if the board has something else. Returns whether all passed."""
    tests, user_names = choose_tests(names)
    flash_if_needed(port)
    start = time.monotonic()
    failed, times = run_kernel_tests(port, tests) if tests else (0, [])
    user_failed, user_times = run_user_tests(port, user_names)
    failed += user_failed

    count = len(tests) + len(user_names)
    total = round(time.monotonic() - start)
    if failed:
        print(f"{failed} of {count} failed, {total} s")
    else:
        print(f"all {count} passed, {total} s")
    if total > ALL_S:  # test/all.sh looks for the first words of both lines
        print(f"over the limit: the board's tests took {total} s, {total - ALL_S} s more than {ALL_S} s")
        print(describe_slowest(times + user_times))
    return not failed
