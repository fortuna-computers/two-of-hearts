#!/usr/bin/env python3
"""audit.py [--no-build] [--no-board]: what the system uses, against its limits. It sets no limit: each
is read from the file that holds it, or named below with where it was decided.

It builds the kernel for the Nano and runs `make test-small`, reads the times in the newest report of the
full battery, and asks the board, if nobody holds it. Status 1 if a limit was passed, 2 if something
couldn't be measured."""
import argparse
import csv
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
NANO = ROOT / "build/nano/os"
KB, MB = 1024, 1024 * 1024
NEAR = 80  # % of a limit from which it is marked

FLASH = 16 * MB
PSRAM = 32 * MB
SRAM = (768 - 128) * KB  # without the part that the L2 cache takes (design.md "Clock and memory")
SRAM_AT, PSRAM_AT = (0x4FF00000, 0x4FFC0000), (0x48000000, 0x4C000000)

TESTING_S = 300     # DECISIONS "The whole battery in under 5 minutes"
SRAM_FREE = 256 * KB  # DECISIONS "At least 256 KB of SRAM free"; only reported, here
STACK_PERCENT = 90   # kshell/check.c
OWNER = "audit"      # in the board's lock

rows, notes = [], []


def size(n):
    return f"{n / MB:.2f} MB" if n >= MB else f"{n / KB:.0f} KB"


def percents(n):
    return f"{n}%"


def seconds(n):
    return f"{n} s"


def add(what, used, limit=None, show=size, of=None, at_least=False):
    """limit: one that was decided. of: only how much there is. at_least: it is the least, not the most."""
    if limit is None:
        state = "no limit set"
    elif at_least and used < limit:
        state = "UNDER"
    elif not at_least and used > limit:
        state = "OVER"
    else:
        part = 100 * limit / used if at_least else 100 * used / limit
        state = "near" if part >= NEAR else "ok"
    total = limit if limit is not None else of
    percent = f"{100 * used / total:.0f}%" if total and not at_least and show != percents else ""
    bound = "" if total is None else ("at least " if at_least else "") + show(total)
    rows.append((what, show(used), bound, percent, state))


def unknown(what, why):
    rows.append((what, "?", "", "", "NOT MEASURED"))
    notes.append(f"{what}: {why}")


def start(command):
    return subprocess.Popen(command, cwd=ROOT, text=True, errors="replace",
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def text_of(command):
    return subprocess.run(command, cwd=ROOT, text=True, errors="replace",
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout


def test_times():
    """From the newest report with the board's time: a battery that didn't build has none."""
    def order(path):
        date, number = re.fullmatch(r"battery-(\d{4}-\d\d-\d\d)(?:-(\d+))?", path.stem).groups()
        return date, int(number or 1)
    for path in sorted((ROOT / ".claude/reports").glob("battery-*.md"), key=order, reverse=True):
        text = path.read_text()
        board = re.search(r"nano-test[^\n\d]{0,12}(\d+) s", text)
        total = re.search(r"\btesting(?: total)?:? (\d+) s", text, re.I)
        if board and total:
            break
    else:
        return unknown("testing", "no report of a battery has its times")
    add("testing, all suites", int(total[1]), TESTING_S, seconds)
    add("testing, the board's", int(board[1]), TESTING_S, seconds)
    for suite in ("test", "test-threads", "test-memory"):
        if found := re.search(rf"(?<![\w-]){suite}(?![\w-])[^\n\d]{{0,12}}(\d+) s", text):
            add(f"testing, {suite}", int(found[1]), show=seconds)
    notes.append(f"testing: from {path.relative_to(ROOT)}")
    commit = re.search(r"\b[0-9a-f]{7,8}\b", (ROOT / ".claude/FAILURE.md").read_text())
    if commit and commit[0][:7] not in text:
        notes.append(f"testing: FAILURE.md is of another battery, at {commit[0]}, without a report: older times")


def flash():
    with open(ROOT / "platform/nano/partitions.csv") as file:
        lines = [[cell.strip() for cell in line] for line in csv.reader(file) if not line[0].startswith("#")]
    room = {line[0]: int(line[4], 16) for line in lines}
    kernel, rom = ((NANO / name).stat().st_size for name in ("two-of-hearts.bin", "rom.img"))
    add("flash: kernel", kernel, room["kernel"])
    add("flash: /rom", rom, room["rom"])
    add("flash: kernel and /rom", kernel + rom, of=FLASH)


def fixed_memory():
    """What the kernel takes before it starts: code, constants and static variables, with IDF and the drivers."""
    sram = psram = 0
    line = re.compile(r"\] (\S+)\s+\S+\s+([0-9a-f]{8}) [0-9a-f]+ ([0-9a-f]+) \S* +(\w*A\w*) ")
    for name, address, length, _ in line.findall(text_of(["readelf", "-SW", str(NANO / "two-of-hearts.elf")])):
        address, length = int(address, 16), int(length, 16)
        if "dummy" in name:  # only keeps room for another section
            continue
        sram += length if SRAM_AT[0] <= address < SRAM_AT[1] else 0
        psram += length if PSRAM_AT[0] <= address < PSRAM_AT[1] else 0
    if not sram or not psram:
        return unknown("fixed memory", "readelf shows no sections in the SRAM or the PSRAM")
    add("SRAM: fixed", sram, of=SRAM)
    add("PSRAM: fixed", psram, of=PSRAM)


def small(output):
    found = re.search(r"memory: (\d+) KB of (\d+)", output)
    if not found:
        return unknown("idle kernel (test-small)", "make test-small: " + output.strip()[-300:])
    add("idle kernel (test-small)", int(found[1]) * KB, int(found[2]) * KB)


def board():
    """Kshell pauses the programs for some seconds."""
    lock = str(ROOT / "scripts/board-lock.sh")
    what = "the running board"
    if subprocess.run([lock, "take", OWNER], capture_output=True).returncode != 0:
        return unknown(what, "in use by: " + text_of([lock, "show"]).splitlines()[0])
    try:
        output = text_of(["bash", "-c", f'. "${{IDF_PATH:-$HOME/esp/esp-idf}}/export.sh" >/dev/null 2>&1; '
                          f'BOARD_OWNER="{OWNER}" timeout 60 python scripts/pc-link.py --nano kshell '
                          'heap tasks check "show graphics" log'])
    finally:
        subprocess.run([lock, "release", OWNER], capture_output=True)
    parts = dict(re.findall(r"^kshell> (.+)\n((?:(?!kshell> ).*\n?)*)", output, re.M))
    heap = dict(re.findall(r"^(total|free|largest free piece) +(\d+) bytes", parts.get("heap", ""), re.M))
    if len(heap) < 3:
        return unknown(what, output.strip()[-300:] or "no answer")
    free = int(heap["free"])
    add("PSRAM: used, running", PSRAM - free, of=PSRAM)
    add("PSRAM: free, running", free, MB, at_least=True)
    # The log's line comes before the card, the C6 and the radio start, and they take tens of KB: it can only fail
    # the limit, not keep it.
    log = parts.get("log", "")
    early = re.search(r"(\d+) KB of the internal memory are free", log)
    if early and int(early[1]) * KB < SRAM_FREE:
        add("SRAM: free, before the radio", int(early[1]) * KB, SRAM_FREE, at_least=True)
    else:
        if early:
            add("SRAM: free, before the radio", int(early[1]) * KB, of=SRAM)
        unknown("SRAM: free, all drivers on", f"the kernel has no value for it; the limit is {size(SRAM_FREE)}")
    # Only the kernel's threads, as check does: the priority of a program has two words, "program normal".
    stacks = [(100 * int(used) / int(most), name.strip()) for name, used, most in re.findall(
        r"^(\S+(?: \S+)*) {2,}\w+ {2,}.* (\d+) of (\d+)$", parts.get("tasks", ""), re.M)]
    if stacks:
        percent, name = max(stacks)
        add(f"fullest stack ({name})", round(percent), STACK_PERCENT, percents)
    else:
        unknown("fullest stack", "tasks shows none")
    # Since the mode was set, so with the start of the computer. The limit of 90% is of test/nano/graphics.c, which
    # measures a while of its own.
    for name, show in (("slowest_buffer", percents), ("late_buffers", str)):
        if found := re.search(rf"{name} +(\d+)", parts.get("show graphics", "")):
            add(f"video: {name}, since the start", int(found[1]), show=show)
        else:
            unknown(f"video: {name}", "show graphics doesn't have it")
    notes.append("check, on the board: " + "; ".join(parts.get("check", "?").split("\n")).strip("; "))
    version = re.search(r"kernel: Two of Hearts (\S+)", log)
    notes.append(f"the board runs {version[1] if version else 'an unknown version'}, what was last flashed")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--no-build", action="store_true", help="measure the files in build/ as they are")
    parser.add_argument("--no-board", action="store_true")
    options = parser.parse_args()

    # Each in its own folder of build/, so at the same time.
    small_test = start(["make", "test-small"])
    if not options.no_build:
        nano = start(["make", "nano"])
        output = nano.communicate()[0]
        if nano.returncode != 0:
            notes.append("make nano failed, so the flash and the fixed memory are of an older build: "
                         + output.strip()[-500:])
    test_times()
    try:
        flash()
        fixed_memory()
    except FileNotFoundError as error:
        unknown("flash and fixed memory", f"{error.filename} isn't built")
    small(small_test.communicate()[0])
    if options.no_board:
        unknown("the running board", "--no-board")
    else:
        board()

    version = (ROOT / "build/nano/version.h")
    print("built from", version.read_text().split('"')[1] if version.exists() else "?",
          "- HEAD is", text_of(["git", "rev-parse", "--short=8", "HEAD"]).strip())
    table = [("", "used", "limit or size", "", "")] + rows
    widths = [max(len(row[i]) for row in table) for i in range(5)]
    for row in table:
        print("  ".join(cell.ljust(width) for cell, width in zip(row, widths)).rstrip())
    for note in notes:
        print("-", note)
    states = [row[4] for row in rows]
    sys.exit(1 if "OVER" in states or "UNDER" in states else 2 if "NOT MEASURED" in states else 0)


if __name__ == "__main__":
    main()
