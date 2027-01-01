#!/usr/bin/env python3
"""/rom/bin/init: that the kernel starts it, opens kshell if it ends, and stops and starts it when asked. Each
emulator has an image of its own, whose init is test/programs/as-init.c.

BUILD is the folder with the compiled emulator, PROGRAMS that of the programs. All else is temporary."""
import os
import pathlib
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import traceback

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from pc_link import Emulator, LinkEnded, Refused, TimeLimit  # noqa: E402

BUILD = pathlib.Path(os.environ.get("BUILD", "build/pc"))
PROGRAMS = pathlib.Path(os.environ.get("PROGRAMS", BUILD / "test/programs"))
SOON_S = 60  # only what never comes reaches it: see SOON_US in test.h
ANSWER_S = 6  # what the kernel gives init to answer "stop"
NONE = "init: none in this image"
PROMPT = "kshell> "

failures = 0


def check(condition, what):
    global failures
    if not condition:
        failures += 1
        caller = sys._getframe(1)
        print(f"line {caller.f_lineno}, {threading.current_thread().name}: failed: {what}", flush=True)


def start(tmp, how, init="as-init.prog", options=(), opens_kshell=False):
    """An emulator whose init does what the letter `how` says. init: its file, or None for no init. opens_kshell: at
    once, and then the line "started" may only come when kshell closes."""
    here = tmp / threading.current_thread().name
    tree = here / "rom"
    (tree / "bin").mkdir(parents=True)
    (tree / "how").write_text(how)
    if init:
        shutil.copy(PROGRAMS / init if isinstance(init, str) else init, tree / "bin/init")
    subprocess.run([ROOT / "scripts/make-rom.py", "--version", "1.0", tree, here / "rom.img"], check=True)
    computer = Emulator.start(BUILD / "emulator", here / "two",
                              ["--no-card", "--no-net-clock", "--rom", here / "rom.img", *options], seconds=SOON_S)
    try:
        if not opens_kshell:
            computer.wait_log("kernel: started", SOON_S)
    except BaseException:
        computer.close()
        raise
    return computer


def state(computer):
    """Whether it is running, and its number."""
    return computer.value("init.running").text, int(computer.value("init.number").text)


def check_runs(computer):
    running, number = state(computer)
    check(running == "yes" and number > 0, f"it runs: {running}, {number}")
    return number


def check_stopped(computer):
    found = state(computer)
    check(found == ("no", 0), f"it doesn't run: {found}")


def check_no_kshell(computer):
    """In all that the emulator wrote so far."""
    check(PROMPT not in computer.read_output(), "kshell didn't open")


def check_kshell(computer, reason, after=0):
    """It is open, with this reason, also on a new screen; it closes, and the computer goes on without init."""
    computer.wait_log(reason, SOON_S, after)
    computer.type_in_kshell("help exit\r")
    computer.wait_log("help exit", SOON_S, after)
    computer.type_in_kshell("exit\r")
    computer.wait_log("kernel: started", SOON_S)
    check_stopped(computer)


def wait_output(computer, text, count):
    """Until the emulator has written it so many times, also before and after a restart, which ends the link."""
    limit = time.monotonic() + SOON_S
    while computer.read_output().count(text) < count:
        if time.monotonic() > limit:
            raise TimeLimit(f"not {count} times {text!r} in: {computer.read_output()}")
        time.sleep(0.05)


# ---- The tests, each in a thread ----

def test_runs(tmp):
    with start(tmp, "w") as computer:
        computer.wait_log("init: folder /", SOON_S)
        computer.wait_log("init: ready", SOON_S)
        number = check_runs(computer)
        with computer.open_database(f"/proc/{number}/info") as info:
            check(info["path"] == "/rom/bin/init", f"its path: {info['path']}")
            check("parent" not in info or info["parent"] == 0, "its parent is the kernel")
        check(computer.run("init", "start") == "", "start again does nothing")
        check(check_runs(computer) == number, "the same one")
        check(computer.run("init", "stop") == "", "it ends at once")
        check_stopped(computer)
        computer.run("init", "stop")
        computer.run("init", "start")
        check(check_runs(computer) > number, "a new one")
        computer.run("init", "stop")
        check_no_kshell(computer)


def test_answers_later(tmp):
    with start(tmp, "l") as computer:
        computer.wait_log("init: ready", SOON_S)
        both = [threading.Thread(target=computer.run, args=("init", "stop")) for _ in range(2)]
        for one in both:
            one.start()
        for one in both:
            one.join()
        check_stopped(computer)
        computer.wait_log("init: ended with result 0", SOON_S)
        check_no_kshell(computer)


def test_ignores(tmp):
    with start(tmp, "i") as computer:
        computer.wait_log("init: ready", SOON_S)
        begin = time.monotonic()
        said = computer.run("init", "stop", seconds=SOON_S)
        check(time.monotonic() - begin >= ANSWER_S, "it had its time")
        check("by force" in said, f"the answer says so: {said!r}")
        check_stopped(computer)
        computer.wait_log("init: was stopped", SOON_S)
        check_no_kshell(computer)


def test_stop_at_start(tmp):
    """Before, during or after the start: afterwards it doesn't run."""
    with start(tmp, "w") as computer:
        computer.run("init", "stop")
        check_stopped(computer)
        for _ in range(20):
            starting = threading.Thread(target=computer.run, args=("init", "start"))
            starting.start()
            computer.run("init", "stop")
            starting.join()
        computer.run("init", "stop")
        check_stopped(computer)
        check_no_kshell(computer)


def ends(how, text):
    def test(tmp):
        with start(tmp, how, opens_kshell=True) as computer:
            check_kshell(computer, text)
    return test


def test_removed(tmp):
    with start(tmp, "w") as computer:
        computer.wait_log("init: ready", SOON_S)
        computer.remove(f"/proc/{check_runs(computer)}")
        check_kshell(computer, "init was stopped")
        after = len(computer.log)
        computer.run("init", "start")
        computer.wait_log("init: ready", SOON_S, after)
        check_runs(computer)
        computer.type_in_kshell("\x1c")  # opened by hand, it has no reason
        computer.wait_log("help lists the commands", SOON_S, after)
        computer.type_in_kshell("exit\r")
        check_runs(computer)
        check("init was stopped" not in "\n".join(computer.log[after:]), "the reason was forgotten")


def test_none(tmp):
    with start(tmp, "w", init=None) as computer:
        computer.wait_log(NONE, SOON_S)
        check("init: " not in "\n".join(line for line in computer.log if NONE not in line), "only one line")
        check(computer.run("init", "stop") == "", "nothing to stop")
        try:
            computer.run("init", "start")
            check(False, "start without init")
        except Refused as error:
            check(error.name == "ERROR_FILE_NOT_FOUND", error.name)
        check_stopped(computer)
        check_no_kshell(computer)


def test_no_image(tmp):
    empty = tmp / "empty.img"
    empty.touch()
    with start(tmp, "w", options=["--rom", empty]) as computer:
        computer.wait_log(NONE, SOON_S)
        check_stopped(computer)
        check_no_kshell(computer)


def test_not_a_program(tmp):
    with start(tmp, "w", init=pathlib.Path(__file__), opens_kshell=True) as computer:
        check_kshell(computer, "init can't start: ")
        check("init: ERROR: can't start: " in "\n".join(computer.log), "the log has it too")
        try:
            computer.run("init", "start")
            check(False, "start of a file that isn't a program")
        except Refused as error:
            check(error.name == "ERROR_NOT_A_PROGRAM", error.name)


def test_no_library(tmp):
    with start(tmp, "w", init="use-one.prog", opens_kshell=True) as computer:
        check_kshell(computer, "init can't start: ")


def test_restart(tmp):
    with start(tmp, "w") as computer:
        computer.wait_log("init: ready", SOON_S)
        try:
            computer.run("pc-link", "restart")
        except LinkEnded:
            pass
        wait_output(computer, "init: ready", 2)
        with Emulator.join(tmp / threading.current_thread().name / "two", SOON_S) as again:
            check_runs(again)
        check_no_kshell(computer)


def test_sigterm(tmp):
    for how in "wl":
        threading.current_thread().name += how
        with start(tmp, how) as computer:
            computer.wait_log("init: ready", SOON_S)
            computer.process.terminate()
            check(computer.process.wait(SOON_S) == 0, "the emulator ended well")
            check_no_kshell(computer)


def test_left_out(tmp):
    with start(tmp, "w", options=["--no-init"]) as computer:
        check_stopped(computer)
        check("init: " not in "\n".join(computer.log), "no line about it")
        computer.run("init", "start")
        computer.wait_log("init: ready", SOON_S)
        check_runs(computer)


TESTS = {
    "runs": test_runs, "answers-later": test_answers_later, "ignores": test_ignores,
    "stop-at-start": test_stop_at_start, "ends-0": ends("0", "init ended with result 0"),
    "ends-3": ends("3", "init ended with result 3"), "crashes": ends("c", "init crashed: log says why"),
    "removed": test_removed, "none": test_none, "no-image": test_no_image, "not-a-program": test_not_a_program,
    "no-library": test_no_library, "restart": test_restart, "sigterm": test_sigterm, "left-out": test_left_out,
}


def guard(test, tmp):
    global failures
    try:
        test(tmp)
    except Exception:
        failures += 1
        print(f"{threading.current_thread().name}: failed: {traceback.format_exc()}", flush=True)


def main():
    signal.signal(signal.SIGINT, signal.default_int_handler)  # run.sh starts all with it ignored
    chosen = [name for name in sys.argv[1:] if name in TESTS] or TESTS  # run.sh gives options of the emulator
    with tempfile.TemporaryDirectory() as tmp:
        os.environ["XDG_RUNTIME_DIR"] = tmp
        threads = [threading.Thread(target=guard, name=name, args=(TESTS[name], pathlib.Path(tmp)))
                   for name in chosen]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
    print("RESULT: failed" if failures else "RESULT: ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
