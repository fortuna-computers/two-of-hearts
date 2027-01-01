"""Tests that use the whole system from the PC, as a user does: what they need, and what runs the files of
test/user, on an emulator or on the Nano. Description: doc/internals/pc-tool.md, "User tests"."""
import importlib.util
import os
import pathlib
import subprocess
import time
import traceback
from typing import NamedTuple

from .computer import DEFAULT_PORT, Emulator, Nano
from .library import ROOT
from .link import CRASH_MARK, Crashed, LinkEnded, LinkError, Refused, TimeLimit, make_plain
from .programs import GONE

FOLDER = ROOT / "test/user"
PREFIX = "user/"  # of their names, among those of the kernel's tests
END_S = 10
LOOK_AGAIN_S = 0.02
UNREAD_MOST = 16  # pieces of a program's output, for one that never stops writing


class Kind(NamedTuple):
    """What depends on where the tests run."""
    programs: pathlib.Path  # the folder with those of test/programs, compiled
    soon_s: float  # only what hangs takes so long


_kind = None  # of all the tests of this process


def set_kind(kind):
    """Before any run_file."""
    global _kind
    _kind = kind


# ---- For the tests ----

class CheckFailed(Exception):
    pass


def check(condition, text):
    """text: what should be so, or what was found. The test ends if it isn't."""
    if not condition:
        raise CheckFailed(text)


def program_file(name):
    """The bytes of a program of test/programs, for this computer."""
    return (_kind.programs / f"{name}.prog").read_bytes()


def library_file(name):
    """The bytes of a library of test/libraries, by its whole name, such as "user-test.1"."""
    return (_kind.programs / name).read_bytes()


def soon():
    """The seconds to wait for what should come at once."""
    return _kind.soon_s


def not_threads(test):
    """Marks a test that can't run under ThreadSanitizer, in make test-threads."""
    test.not_threads = True
    return test


def restarts(test):
    """Marks a test that restarts the computer, and returns after the link ended."""
    test.restarts = True
    return test


# ---- The computers ----

class UserEmulator:
    """The emulator of one file."""

    def __init__(self, program, folder, options=("--no-net-clock", "--no-init"), environment=None):
        self._how = program, folder, options, environment
        self._folder = folder
        self._started = None

    def connect(self, again):
        """again: not to the one that runs, if any, but to a new one."""
        if again or not self._started:
            self._kill()
            self._started = Emulator.start(*self._how, seconds=soon())
            self._started.wait_log("kernel: started", soon())
            self._started.link.close()  # each test has its own
        return Emulator.join(self._folder, soon())

    def _kill(self):
        if self._started:
            self._started.process.kill()
            self._started.close()
            self._started = None

    def end(self):
        """It ends by itself, so that it can still say what it found, as with ThreadSanitizer. Returns what went
        wrong, or None."""
        if not self._started:
            return None
        process, problem = self._started.process, None
        process.terminate()
        try:
            if status := process.wait(END_S):
                problem = f"the emulator ended with status {status}:\n{self._started.read_output()}"
        except subprocess.TimeoutExpired:
            problem = f"the emulator didn't end in {END_S} s"
        self._kill()
        return problem


class UserBoard:
    """The board, which starts once for all the files."""

    def __init__(self, port=DEFAULT_PORT):
        self._port = port
        self._started = False

    def connect(self, again):
        """again: after a reset."""
        if again or not self._started:
            self._started = False
            with Nano.start(self._port) as board:
                board.wait_log("kernel: started", soon())
                board.run("init", "stop")  # the tests use the keyboard and the screen
            self._started = True
        return Nano.join(self._port, soon())


# ---- One test ----

def _keep_outputs(computer):
    """From now on, what the programs of the test write to its pipes is kept. Returns the list, with a
    (program, label, pieces) for each pipe."""
    kept, start = [], computer.start_program

    def keep(program, label):
        stream, pieces = getattr(program, label), []
        if not stream:
            return
        read = stream.read

        def read_and_keep(*arguments, **options):
            data = read(*arguments, **options)
            pieces.append(data or b"")
            return data

        stream.read = read_and_keep
        kept.append((program, label, pieces))

    def start_and_keep(*arguments, **options):
        program = start(*arguments, **options)
        keep(program, "output")
        keep(program, "error")
        return program

    computer.start_program = start_and_keep
    return kept


def _read_unread(program, label):
    """What the test left in the pipe. read_and_keep keeps it."""
    try:
        for _ in range(UNREAD_MOST):
            if getattr(program, label).read(seconds=0) is None:
                return
    except (LinkError, ValueError):  # nothing more now, no computer, or the test closed it
        pass


def _describe_error(error, path):
    """With the last line of the test's file that led to it."""
    lines = [frame.lineno for frame in traceback.extract_tb(error.__traceback__) if frame.filename == str(path)]
    place = f"{_short(path)}:{lines[-1]}" if lines else _short(path)
    if isinstance(error, CheckFailed):
        what = str(error)
    elif isinstance(error, Crashed):  # the report is in the log
        what = "the kernel crashed"
    else:
        what = f"{type(error).__name__}: {error}"
    return f"{place}: failed: {what}"


def _short(path):
    return path.relative_to(ROOT) if path.is_relative_to(ROOT) else path


def _read_log(computer):
    """What the computer wrote during the test, with the names of the functions in a crash report."""
    lines, crashed = [], False
    for line in computer.log:
        crashed = crashed or CRASH_MARK in line
        if crashed and line.startswith("\x1b"):  # kshell, which opens after it
            break
        lines += [computer.functions.name_place(make_plain(line)), *computer.functions.explain(line)]
    return lines


def _describe_failure(error, path, computer, outputs):
    lines = [_describe_error(error, path)]
    for program, label, pieces in outputs:
        _read_unread(program, label)
        lines.append(f"program {program.number}, {program.path}, wrote to its {label}:")
        lines += ["    " + line for line in b"".join(pieces).decode("utf-8", "replace").splitlines()]
    if log := _read_log(computer):
        lines += ["the log:", *("    " + line for line in log)]
    return "\n".join(lines)


def _list_programs(computer):
    with computer.open_database("/proc") as programs:
        return set(filter(str.isdigit, programs.keys()))


def _end_programs(computer, before):
    """All but those that there were before the test."""
    limit = time.monotonic() + soon()
    while left := _list_programs(computer) - before:
        if time.monotonic() > limit:
            raise TimeLimit(f"programs that don't end: {' '.join(sorted(left))}")
        for number in left:
            try:
                computer.remove(f"/proc/{number}")
            except Refused as error:
                if error.name not in GONE:
                    raise
        time.sleep(LOOK_AGAIN_S)


def _empty_folder(computer, folder):
    for entry in computer.list(folder):
        path = f"{folder}/{entry.name}"
        if entry.type == "folder":
            _empty_folder(computer, path)
        computer.remove(path)


def _run_test(test, path, connect, again):
    """Returns what went wrong, or None, and whether the next test needs the computer started again."""
    computer = connect(again)
    outputs = []
    try:
        before = _list_programs(computer)
        outputs = _keep_outputs(computer)
        test(computer)
        if not hasattr(test, "restarts"):
            computer.part("pc-link")  # or a crash that its last step caused would be the next test's
        computer.close()
        problem = None
    except Exception as error:
        problem = _describe_failure(error, path, computer, outputs)
        if isinstance(error, (Crashed, LinkEnded)):
            return problem, True
    finally:
        computer.link.close()  # which ends what the test left
    try:
        with connect(False) as computer:  # which waits until it answers
            if hasattr(test, "restarts"):
                computer.run("init", "stop")  # as after each start
            _end_programs(computer, before)
            _empty_folder(computer, "/tmp")
    except LinkError as error:
        cleaning = f"{_short(path)}: failed: cleaning after it: {type(error).__name__}: {error}"
        return "\n".join(filter(None, [problem, cleaning])), True
    return problem, False


# ---- One file ----

def _load_tests(path):
    """Its functions test_*, by name without that, in the order of the file."""
    spec = importlib.util.spec_from_file_location(f"user_test_{path.stem.replace('-', '_')}", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    tests = {name.removeprefix("test_"): test for name, test in vars(module).items()
             if name.startswith("test_") and callable(test) and test.__module__ == module.__name__}
    if not tests:
        raise LinkError(f"{_short(path)} has no function test_*")
    return tests


def run_file(path, connect, only=None):
    """Runs its tests, or only this one. connect(again) gives a computer that is only the test's; again: one that
    has just started. Returns a list with (name, what went wrong or None, seconds) for each that ran. A mistake in
    the file is the failure of a test "file"."""
    try:
        tests = _load_tests(path)
    except Exception as error:
        return [("file", _describe_error(error, path), 0)]
    if only and only not in tests:
        raise LinkError(f"{_short(path)} has no test {only}; it has: {' '.join(tests)}")
    results, again = [], False
    for name, test in tests.items():
        if only and name != only or os.environ.get("SANITIZE") and hasattr(test, "not_threads"):
            continue
        start = time.monotonic()
        problem, again = _run_test(test, path, connect, again)
        results.append((name, problem, time.monotonic() - start))
    return results


# ---- Their names ----

def is_name(name):
    return name.startswith(PREFIX)


def list_names():
    return [PREFIX + path.stem for path in sorted(FOLDER.glob("*.py"))]


def find(name):
    """The file of a name such as user/programs:stuck, and the test in it, or None."""
    file, _, only = name.partition(":")
    if file not in list_names():
        raise LinkError(f"no test {file}; they are in {FOLDER}")
    return FOLDER / f"{file.removeprefix(PREFIX)}.py", only or None


def describe(results):
    """Such as "3 tests", and the lines to show of those that failed."""
    failed = [(name, problem) for name, problem, _ in results if problem]
    count = f"{len(results)} test{'' if len(results) == 1 else 's'}"
    lines = [line for name, problem in failed for line in (f"{name}:", *("    " + one for one in problem.splitlines()))]
    return f"{len(failed)} of {count}" if failed else count, lines
