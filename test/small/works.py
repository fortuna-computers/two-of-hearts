#!/usr/bin/env python3
"""The emulator with the limits of a small microcontroller still works: a program, the card, the
PC link, kshell and restarts. BUILD is the folder with the compiled emulator."""
import concurrent.futures
import os
import pathlib
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent.parent / "scripts"))
from pc_link import Emulator, LinkEnded  # noqa: E402

BUILD = os.environ["BUILD"]
SOON_S = 60  # only what never comes reaches it: see SOON_US in test.h
LOG_SIZE = OUTPUT_SIZE = 4096  # as in platform_limits.h
REQUESTS = 8

failures = 0


def check(condition, what):
    global failures
    if not condition:
        failures += 1
        print(f"line {sys._getframe(1).f_lineno}: failed: {what}", flush=True)


def make_card(path):
    subprocess.run(["truncate", "-s", "40M", path], check=True)
    subprocess.run(["mkfs.fat", "-F", "32", "-s", "1", path], check=True, stdout=subprocess.DEVNULL,
                   env={**os.environ, "PATH": os.environ["PATH"] + ":/usr/sbin:/sbin"})


def wait_card(computer):
    """Until it is mounted. A card that isn't has no item."""
    limit = time.monotonic() + SOON_S
    while not list(computer.items("fs.mounted")):
        if time.monotonic() > limit:
            check(False, "the card isn't mounted")
            return
        time.sleep(0.02)


def test_start(computer):
    for text in ("kernel: started", "fs: sd: mounted, FAT32", "Hello from a program", "Goodbye"):
        computer.wait_log(text, SOON_S)


def test_requests(computer):
    names = [part.name for part in computer.parts()]
    check({"fs", "pc-link", "ramdisk", "resolver", "sd"} <= set(names), f"the parts are {names}")
    with concurrent.futures.ThreadPoolExecutor(REQUESTS) as threads:
        answers = list(threads.map(lambda _: computer.part("fs").name, range(REQUESTS)))
    check(answers == ["fs"] * REQUESTS, f"the answers are {answers}")


def test_disk_restart(computer):
    before = computer.part("sd").restarts
    computer.run("sd", "restart", seconds=SOON_S)
    wait_card(computer)
    check(computer.part("sd").restarts == before + 1, "sd wasn't restarted")


def test_kshell(computer):
    # More lines than the log keeps.
    while sum(len(line) + 1 for line in computer.log) < 2 * LOG_SIZE:
        computer.run("sound", "restart", seconds=SOON_S)
    first, last = computer.log[0], computer.log[-1]

    log = computer.kshell("log", SOON_S)
    check(last in log, f"no {last!r} in the log: {log}")
    check(first not in log, "the log still has its first line")
    found = computer.kshell("check", SOON_S)
    check(found.strip() == "Nothing looks wrong.", f"check found: {found}")

    maps = pathlib.Path(f"/proc/{computer.process.pid}/maps").read_text()
    address = maps.partition("-")[0]  # the emulator's own first page
    shown = computer.kshell(f"ram {address} {OUTPUT_SIZE}", SOON_S)
    check(shown.rstrip().endswith("(the rest didn't fit in 4 KB)"), f"ram ends with {shown[-100:]!r}")
    computer.close_kshell()


def test_computer_restart(computer, folder):
    try:
        computer.run("pc-link", "restart")
    except LinkEnded:
        pass
    with Emulator.join(folder, seconds=SOON_S) as again:
        wait_card(again)
        check(again.part("sd").restarts == 0, "it didn't start from zero")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        card, folder = f"{tmp}/card.img", f"{tmp}/folder"
        make_card(card)
        options = ["--no-net-clock", "--no-init", "--card", card, "--program", f"{BUILD}/test/programs/hello.prog"]
        with Emulator.start(f"{BUILD}/emulator", folder, options) as computer:
            test_start(computer)
            test_requests(computer)
            test_disk_restart(computer)
            test_kshell(computer)
            test_computer_restart(computer, folder)
    print("RESULT: failed" if failures else "RESULT: ok")
    sys.exit(1 if failures else 0)


main()
