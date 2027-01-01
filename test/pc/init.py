#!/usr/bin/env python3
"""/rom/bin/init: that the kernel starts it, opens kshell if it ends, and stops and starts it when asked. Each
emulator has an image of its own, whose init is test/programs/as-init.c. At the end, what the real one does when the
terminal falls, with an image whose terminal is test/programs/shell-child.c, and its home folder, with the real terminal
and shell and a card for each case; the rest of it: test/user/init.py.

BUILD is the folder with the compiled emulator, PROGRAMS that of the programs. All else is temporary."""
import os
import pathlib
import shutil
import signal
import struct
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


def start(tmp, how, init="as-init.prog", options=(), opens_kshell=False, files=None):
    """An emulator whose init does what the letter `how` says. init: its file, or None for no init. opens_kshell: at
    once, and then the line "started" may only come when kshell closes. files: others of /rom, as path: file."""
    here = tmp / threading.current_thread().name
    tree = here / "rom"
    (tree / "bin").mkdir(parents=True)
    (tree / "how").write_text(how)
    if init:
        shutil.copy(PROGRAMS / init if isinstance(init, str) else init, tree / "bin/init")
    for path, file in (files or {}).items():
        (tree / path).parent.mkdir(exist_ok=True)
        shutil.copy(file, tree / path)
    subprocess.run([ROOT / "scripts/make-rom.py", "--version", "1.0", tree, here / "rom.img"], check=True)
    computer = Emulator.start(BUILD / "emulator", here / "two",
                              [*([] if "--card" in options else ["--no-card"]), "--no-net-clock",
                               "--rom", here / "rom.img", *options], seconds=SOON_S)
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


def start_real(tmp, options=()):
    """With the real init, and a terminal that ends at once with 100, since its argument says nothing to it."""
    files = {f"lib/{name}": BUILD / "lib" / name for name in ("core.1", "base2h.1", "res2h.1")}
    return start(tmp, "", init=BUILD / "bin/init", options=options,
                 files={**files, "bin/terminal": PROGRAMS / "shell-child.prog"})


def read_screen(computer):
    """Its rows, without the empty ones at the end, and whether the text shows."""
    with computer.open_database("/dev/screen/settings") as settings:
        columns, shows = settings["text_columns"], settings["text_mode"]
    with computer.open_block("/dev/screen/text") as text:
        characters = "".join(chr(cell[0]) for cell in struct.iter_unpack("<HBB", text.read()))
    rows = [characters[at:at + columns].rstrip() for at in range(0, len(characters), columns)]
    return "\n".join(rows).rstrip("\n"), shows


def wait_screen(computer, text):
    limit = time.monotonic() + SOON_S
    while (found := read_screen(computer)) != (text, True):
        if time.monotonic() > limit:
            raise TimeLimit(f"the screen has {found}, not {text!r}")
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


def test_gives_up(tmp):
    """The terminal falls 3 times: a message, a key, and all again, below it. The keyboard is in use at first."""
    fallen = "\nterminal ended 3 times in a row, right after it opened, with result 100\nPress a key to try again"
    with start_real(tmp) as computer:
        with computer.open_stream("/dev/keyboard/events"):
            wait_screen(computer, fallen)
            computer.wait_log("init: the keyboard: ", SOON_S)
        while sum("Press a key" in line for line in computer.log) < 2:  # init has the keyboard only some time later
            computer.press("A")
            time.sleep(0.2)
        wait_screen(computer, fallen + fallen)
        check(computer.run("init", "stop") == "", "it stops while it waits for a key")
        check(not read_screen(computer)[1], "the text doesn't show any more")
        check_stopped(computer)
        check_no_kshell(computer)


def make_card(tmp, setting):
    """A card whose settings of init have this program."""
    card = tmp / threading.current_thread().name / "card"
    (card / "settings").mkdir(parents=True)
    (card / "settings/init").write_text(f"program = '{setting}'\n")
    return card


def runs(computer, path):
    with computer.open_database("/proc") as programs:
        numbers = [name for name in programs.keys() if name.isdigit()]
    for number in numbers:
        try:
            with computer.open_database(f"/proc/{number}/info") as info:
                if info["path"] == path:
                    return True
        except Refused:  # it has just ended
            pass
    return False


def test_forced(tmp):
    """A program that ignores "stop" is ended by force, and init still ends by itself."""
    card, program = make_card(tmp, '"/sd/deaf program" deaf'), "/sd/deaf program"
    shutil.copy(PROGRAMS / "shell-child.prog", card / "deaf program")
    with start_real(tmp, options=["--card", card]) as computer:
        limit = time.monotonic() + SOON_S
        while not runs(computer, program):
            if time.monotonic() > limit:
                raise TimeLimit("it doesn't open what the setting says")
            time.sleep(0.05)
        check(computer.run("init", "stop") == "", "init ended by itself")
        computer.wait_log("is ended by force", SOON_S)
        check_stopped(computer)
        check(not runs(computer, program), "nothing is left")


def wrong_setting(setting, reason):
    """It is as a program that isn't there: the terminal comes after one try."""
    def test(tmp):
        with start_real(tmp, options=["--card", make_card(tmp, setting)]) as computer:
            computer.wait_log("init: terminal ended with result 100", SOON_S)
            said = [line for line in computer.log if "init: the program in /settings/init: " in line]
            check(len(said) == 1 and said[0].endswith(reason), f"it says why, once: {said}")
    return test


# ---- The home folder ----

PROMPT_OF_SHELL = "\u2665>"


def make_image(path):
    """An empty card, whole at once at that path, as a card that is put in."""
    new = path.with_suffix(".new")
    with open(new, "wb") as file:
        file.truncate(64 * 1024 * 1024)
    subprocess.run([shutil.which("mkfs.fat") or "/usr/sbin/mkfs.fat", "-F", "32", new], check=True,
                   stdout=subprocess.DEVNULL)
    new.rename(path)


def start_shell(tmp, card):
    """With the real init, terminal and shell. card: its folder or image, which need not exist."""
    files = {f"lib/{path.name}": path for path in (BUILD / "lib").glob("*.[0-9]")}
    files.update({f"bin/{name}": BUILD / "bin" / name for name in ("terminal", "shell")})
    return start(tmp, "", init=BUILD / "bin/init", options=["--card", card], files=files)


GREETING = "help lists the commands."


def wait_prompt(computer, folder):
    """Until the shell asks for its first line, on an empty screen, in this folder."""
    wait_screen(computer, f"{GREETING}\n{folder} {PROMPT_OF_SHELL}")


def new_shell(computer, folder, before):
    """After `exit`, in the folder `folder`. before: that of the shell that ends."""
    computer.type("env HOME\n")
    prompt = f"{before} {PROMPT_OF_SHELL}"
    wait_screen(computer, f"{GREETING}\n{prompt} env HOME\n/home\n{prompt}")
    computer.type("exit\n")
    wait_prompt(computer, folder)


def lines_of_init(computer):
    """Those about the folders."""
    return [line.split("init: ", 1)[1] for line in computer.log
            if "init: " in line and ("/sd" in line or "/home" in line or "init: /: " in line)]


def names(computer, path):
    return sorted(entry.name for entry in computer.list(path))


def here(tmp):
    path = tmp / threading.current_thread().name
    path.mkdir()
    return path


def test_home_made(tmp):
    """It is created, and the log says so once."""
    card = tmp / "made-card"
    card.mkdir()
    with start_shell(tmp, card) as computer:
        wait_prompt(computer, "/home")
        new_shell(computer, "/home", "/home")
        check(names(computer, "/sd/home") == [], "it is there, and empty")
        found = lines_of_init(computer)
        check(found == ["created /sd/home"], f"said once: {found}")


def test_home_there(tmp):
    card = tmp / "there-card"
    (card / "home").mkdir(parents=True)
    (card / "home/mine").write_text("kept")
    with start_shell(tmp, card) as computer:
        wait_prompt(computer, "/home")
        check(computer.read_file("/sd/home/mine") == b"kept", "the file stays")
        check(lines_of_init(computer) == [], f"nothing to say: {lines_of_init(computer)}")


def test_home_card_later(tmp):
    """Without a card it is /. One that is put in gets the home at the next opening, and / again without it."""
    card = tmp / "later.img"
    with start_shell(tmp, card) as computer:
        wait_prompt(computer, "/")
        check(lines_of_init(computer) == [], f"no error without a card: {lines_of_init(computer)}")
        make_image(card)
        computer.wait_log("fs: sd: ", SOON_S)
        new_shell(computer, "/home", "/")
        check(names(computer, "/sd/home") == [], "it is there")
        after = len(computer.log)
        card.rename(tmp / "later-out.img")
        computer.wait_log("sd: ", SOON_S, after)
        limit = time.monotonic() + SOON_S
        while "sd" in names(computer, "/") and time.monotonic() < limit:
            time.sleep(0.05)
        new_shell(computer, "/", "/home")
        found = lines_of_init(computer)
        check(found == ["created /sd/home"], f"nothing more: {found}")


def test_home_is_a_file(tmp):
    card = tmp / "file-card"
    card.mkdir()
    (card / "home").write_text("a file")
    with start_shell(tmp, card) as computer:
        wait_prompt(computer, "/sd")
        new_shell(computer, "/sd", "/sd")
        check(computer.read_file("/sd/home") == b"a file", "the file is as before")
        found = lines_of_init(computer)
        check(len(found) == 1 and found[0].startswith("/home: "), f"the reason, once: {found}")


def test_home_read_only(tmp):
    card = here(tmp) / "card.img"
    make_image(card)
    card.chmod(0o444)
    threading.current_thread().name += "-run"
    with start_shell(tmp, card) as computer:
        wait_prompt(computer, "/sd")
        found = lines_of_init(computer)
        check(len(found) == 1 and found[0].startswith("/sd/home: "), f"the reason: {found}")


def test_home_read_only_there(tmp):
    card = here(tmp) / "card.img"
    make_image(card)
    threading.current_thread().name += "-first"
    with start_shell(tmp, card) as computer:
        wait_prompt(computer, "/home")
    card.chmod(0o444)
    threading.current_thread().name += "-then"
    with start_shell(tmp, card) as computer:
        wait_prompt(computer, "/home")
        check(lines_of_init(computer) == [], f"nothing to say: {lines_of_init(computer)}")


TESTS = {
    "runs": test_runs, "answers-later": test_answers_later, "ignores": test_ignores,
    "stop-at-start": test_stop_at_start, "ends-0": ends("0", "init ended with result 0"),
    "ends-3": ends("3", "init ended with result 3"), "crashes": ends("c", "init crashed: log says why"),
    "removed": test_removed, "none": test_none, "no-image": test_no_image, "not-a-program": test_not_a_program,
    "no-library": test_no_library, "restart": test_restart, "sigterm": test_sigterm, "left-out": test_left_out,
    "gives-up": test_gives_up, "forced": test_forced,
    "setting-quote": wrong_setting('/rom/bin/terminal "a', "a quote isn't closed"),
    "setting-empty": wrong_setting("", "it is empty"),
    "setting-pipe": wrong_setting("/rom/bin/terminal | b", "only one program and its arguments can be there"),
    "home-made": test_home_made, "home-there": test_home_there, "home-card-later": test_home_card_later,
    "home-is-a-file": test_home_is_a_file, "home-read-only": test_home_read_only,
    "home-read-only-there": test_home_read_only_there,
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
