"""Our own small tools of /rom/bin: base64, clear, df, file, ps, stat and uptime. Only in the emulator: the board has ps in
test_smoke of tools.py."""
import base64
import datetime
import importlib.util
import os
import random
import shutil
import struct
import subprocess
import tempfile
import time
from pathlib import Path

from pc_link import Emulator
from pc_link.library import ROOT
from pc_link.picture import Picture
from pc_link.user_test import check, not_threads, only_emulator, program_file, soon

spec = importlib.util.spec_from_file_location("tools_tests", Path(__file__).with_name("tools.py"))
tools = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tools)
run_here, says = tools.run_here, tools.says

SOUNDS = ROOT / "test/sound-files"
CARD_SIZE = 64 * 1024 * 1024


def write(computer, name, data):
    computer.write_file(f"/tmp/{name}", data)


def link(computer, path, to):
    says(computer, f"ln -s {to} {path}", "")


# ---- What holds for all ----

@only_emulator
def test_wrong_options(computer):
    for tool, more in (("base64", " [-d] [-w COLUMNS] [FILE]"), ("clear", ""), ("df", " [-h] [PATH...]"),
                       ("file", " FILE..."), ("ps", ""), ("stat", " FILE..."), ("uptime", "")):
        for arguments in ("-x", "--help"):
            found = run_here(computer, f"{tool} {arguments}")
            check(found == (b"", 2, f"usage: {tool}{more}\n".encode()), f"{tool} {arguments}: {found}")
    for line in ("base64 -w", "base64 -w x", "base64 -w -1", "base64 a b", "file", "stat", "clear a", "ps 1", "uptime a"):
        output, result, error = run_here(computer, line)
        check(output == b"" and result == 2 and error.startswith(b"usage: "), f"{line}: {output} {result} {error}")


@only_emulator
def test_one_that_is_not_there(computer):
    """Those beside it are shown all the same."""
    write(computer, "a", b"text")
    write(computer, "b", b"")
    says(computer, "file a none b", "a: ASCII text\nb: empty\n", 1, rb"file: none: no such file or folder\n")
    says(computer, "stat a none b", r"(?s)path: /tmp/a\n.*path: /tmp/b\n.*", 1, rb"stat: none: no such file or folder\n")
    says(computer, "df /tmp none /rom", r".*\ntmp .* /tmp\nrom .* /rom\n", 1, rb"df: none: no such file or folder\n")
    says(computer, "base64 none", "", 1, rb"base64: none: no such file or folder\n")
    says(computer, "file ''", "", 1, rb'file: "": .*\n')


@only_emulator
def test_lost_output(computer):
    """What can't be written is an error, but for a reader that had enough, where nobody needs to hear of it."""
    write(computer, "large", bytes(100000))
    says(computer, "sh -c 'base64 large; echo $? >result' | head -n 1; cat result", "A{76}\n1\n")


# ---- base64 ----

@only_emulator
@not_threads
def test_base64(computer):
    """As Python's, for each size, which decides the end, and for one of many pieces."""
    data = random.Random(1).randbytes(300 * 1024)
    for size in (*range(101), 4095, 4096, 4097, len(data)):
        write(computer, f"d{size}", data[:size])
    write(computer, "script", "".join(f"base64 -w 0 d{size}\necho\n" for size in range(101)).encode())
    output, result, _ = run_here(computer, "sh script")
    expected = b"".join(base64.b64encode(data[:size]) + b"\n" for size in range(101))
    check(result == 0 and output == expected, f"0 to 100 bytes: {output[:500]}")
    for size in (0, 56, 57, 58, 100, 4095, 4096, 4097, len(data)):
        output, result, _ = run_here(computer, f"base64 d{size}")
        check(result == 0 and output == base64.encodebytes(data[:size]), f"{size} bytes: {output[:200]}")
    output, _, _ = run_here(computer, f"base64 -w 0 <d{len(data)}")
    check(output == base64.b64encode(data), "300 KB in one line")
    says(computer, "base64 -w10 d9", r"(.{10}\n.{2}\n)")
    says(computer, "base64 -w 4 d6", r"(.{4}\n){2}")


@only_emulator
@not_threads
def test_base64_back(computer):
    data = random.Random(2).randbytes(300 * 1024)
    for name, options in (("lines", []), ("one", ["-w", "0"]), ("short", ["-w", "7"])):
        made = subprocess.run(["base64", *options], input=data, stdout=subprocess.PIPE, check=True).stdout
        write(computer, name, made)
        output, result, error = run_here(computer, f"base64 -d {name}")
        check(result == 0 and output == data and not error, f"{name}: {len(output)} bytes, {result}, {error}")
    for size in range(1, 10):
        write(computer, "coded", base64.b64encode(data[:size]).replace(b"=", b"=\r\n"))
        check(run_here(computer, "base64 -d <coded") == (data[:size], 0, b""), f"{size} bytes back")
    says(computer, "base64 -d </dev/null", "")
    for text, output, why in (("aGVs*bG8=", "hel", "at byte 5"), ("aGVsb G8=", "hel", "at byte 6"), ("aGVsbG8", "hel", "it ends too early"),
                              ("aGVsbG8==", "hel", "at byte 9"), ("aGVsbG8=aGVs", "hel", "at byte 9"), ("a===", "", "at byte 2"),
                              ("aGVsbG=", "hel", "it ends too early"), ("=", "", "at byte 1")):
        says(computer, f"printf %s '{text}' | base64 -d", output, 1, f"base64: the input: not base64.*{why}\n".encode())


# ---- The computer ----

@only_emulator
def test_ps(computer):
    child = computer.start_program(tools.SH, "-c", "sleep 100; true", folder="/tmp", env={"PATH": "/rom/bin"}, pipes=("output",))
    limit = time.monotonic() + soon()
    while True:
        output, result, error = run_here(computer, "ps; true")
        check(result == 0 and not error, f"{result} {error}")
        lines = output.decode().splitlines()
        programs = {int(words[0]): words[1:] for words in map(str.split, lines[1:])}
        sleeping = [words for words in programs.values() if words[4] == "sleep"]
        if sleeping:
            break
        check(time.monotonic() < limit, output)
    check(lines[0].split() == ["PID", "PPID", "STATE", "TIME", "MEM", "NAME"], lines[0])
    check(list(programs) == sorted(programs), "in the order of their numbers")
    check(sleeping[0][:2] == [str(child.number), "running"], f"sleep is a child of {child.number}: {output}")
    itself = [words for words in programs.values() if words[4] == "ps"]
    check(len(itself) == 1 and programs[int(itself[0][0])][4] == "sh", f"ps, which sh started: {output}")
    check(programs[1][2] == "-" and programs[1][4] == "pc-link", f"a module: {lines[1]}")
    with computer.open_database(f"/proc/{child.number}/info") as info:
        check(info["memory"] // 1024 in range(100, 1024), "its memory is less than 1 MB")
        shown = programs[child.number][3]
        check(shown.endswith("K") and abs(int(shown[:-1]) - info["memory"] / 1024) <= 1, f"{shown}, and it is {info['memory']}")
    child.end()


@only_emulator
def test_uptime_and_clear(computer):
    says(computer, "uptime", r" \d\d:\d\d:\d\d up 0:\d\d\n")
    here = datetime.datetime.now(datetime.timezone(datetime.timedelta(hours=-3)))
    output, _, _ = run_here(computer, "uptime", TZ="<-03>3")
    hour, minute = map(int, output.split()[0].split(b":")[:2])
    apart = abs(hour * 60 + minute - here.hour * 60 - here.minute)
    check(min(apart, 1440 - apart) <= 1, f"in local time: {output}, and here {here}")
    found = run_here(computer, "clear")
    check(found == (b"\x1b[H\x1b[2J\x1b[3J", 0, b""), f"clear: {found}")


# ---- df ----

@only_emulator
@not_threads
def test_df(computer):
    """With a card of its own, since a folder of the PC doesn't say how much fits."""
    head = r"Filesystem +1K-blocks +Used +Available Use% Mounted on\n"
    nothing = r"( +-){4} "
    says(computer, "df", rf"{head}(sd{nothing}/sd\n)?")
    says(computer, "df /rom /tmp / /dev/null /bin/sh .",
         f"{head}rom{nothing}/rom\ntmp{nothing}/tmp\n-{nothing}/\ndev{nothing}/dev\nrom{nothing}/rom\ntmp{nothing}/tmp\n")
    with tempfile.TemporaryDirectory() as folder:
        card = Path(folder, "card.img")
        with open(card, "wb") as file:
            file.truncate(CARD_SIZE)
        subprocess.run([shutil.which("mkfs.fat") or "/usr/sbin/mkfs.fat", "-F", "32", card], check=True,
                       stdout=subprocess.DEVNULL)
        program = ROOT / os.environ.get("BUILD", "build/pc") / "emulator"
        options = ("--no-net-clock", "--no-init", "--card", str(card))
        with Emulator.start(program, folder, options, seconds=soon()) as other:
            other.wait_log("fs: sd: mounted", soon())
            other.write_file("/sd/file", bytes(20 * 1024 * 1024))
            check_card(other, head)


def check_card(computer, head):
    computer.make_folder("/sd/deep")
    link(computer, "/tmp/up", "../sd/deep")
    link(computer, "/sd/deep/out", "../../tmp")
    with computer.open_database("/dev/sd/settings") as card:
        size, free = card["size"], card["free"]
    used = size - free
    check(size == CARD_SIZE and used > 20 * 1024 * 1024, f"{size} bytes, {free} free")
    numbers = rf"{size // 1024} +{used // 1024} +{free // 1024} +{-(-used * 100 // size)}%"
    line = rf"/dev/sd +{numbers} /sd\n"
    for where in ("", "/sd", "/sd/file", "/tmp/up", "/sd/deep/out/up"):
        says(computer, f"df {where}", head + line)
    says(computer, "df /sd/deep/out/", rf"{head}tmp.* /tmp\n")
    says(computer, "df -h", rf"Filesystem +Size +Used +Available Use% Mounted on\n/dev/sd +64M +2\dM +4\dM +\d\d% /sd\n")


# ---- stat and file ----

@only_emulator
def test_stat(computer):
    write(computer, "a~b", b"12345")
    link(computer, "/tmp/link", "a~b")
    zone = r"20\d\d-\d\d-\d\d \d\d:\d\d:\d\d\.\d{6} -0300"
    marks = rf"date: {zone}\nexecutable: false\nread_only: false\n"
    says(computer, "stat 'a~b'", rf"path: /tmp/a~b\ntype: file\nsize: 5\n{marks}id: \d+\ndevice: \d+\n", TZ="<-03>3")
    says(computer, "stat link", r"(?s)path: /tmp/link\ntype: link\n.*to: a~b\n.*")
    says(computer, "stat /", "path: /\ntype: folder\n")
    says(computer, "stat /tmp", r"(?s)path: /tmp\ntype: folder\ndate: not known\n.*")
    says(computer, "stat /proc/1/info", r"(?s)path: /proc/1/info\ntype: database\n.*")
    says(computer, "stat /proc/1/signals", r"(?s)path: /proc/1/signals\ntype: stream\n.*")
    output, _, _ = run_here(computer, "stat 'a~b'")
    shown = output.decode().split("date: ")[1].split("\n")[0]
    with computer.open_database("/tmp") as folder:
        date = folder["a~0b/date"]
    check(shown == date.replace("T", " ").replace("Z", " +0000"), f"{shown}, and it is {date}")


def make_library_of_the_nano():
    """Only what file reads: 32 bits, and the notes far from the beginning, as the Nano's linker writes them."""
    header = b"\x7fELF\1\1\1" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 3, 243, 1, 0, 52, 0, 0, 52, 32, 2, 0, 0, 0)
    segments = struct.pack("<8I", 1, 0, 0, 0, 9000, 9000, 5, 4) + struct.pack("<8I", 4, 8000, 0, 0, 24, 24, 4, 4)
    return (header + segments).ljust(8000, b"\0") + struct.pack("<3I", 12, 0, 2) + b"TwoOfHearts\0" + bytes(976)


def write_kinds(computer):
    """Names of files, and what each is."""
    elf = bytearray(program_file("hello"))
    elf[18:20] = (243 if elf[18] != 243 else 62).to_bytes(2, "little")
    mp3 = (SOUNDS / "cbr_stereo.mp3").read_bytes()
    tags = sum(byte << 7 * (3 - i) for i, byte in enumerate(mp3[6:10])) + 10
    with tempfile.TemporaryDirectory() as folder:
        Picture(4, 2, bytes(8), [(0, 0, 0)]).save(Path(folder, "picture"))
        png = Path(folder, "picture").read_bytes()
        Path(folder, "zero").write_bytes(b"a")
        tar = subprocess.run(["tar", "-c", "-C", folder, "zero"], stdout=subprocess.PIPE, check=True).stdout
    kinds = {
        "empty": (b"", "empty"),
        "ascii": (b"some\ttext\r\n", "ASCII text"),
        "utf8": ("ação\n".encode(), "UTF-8 text"),
        "cut": (b"a" * 4095 + "ção".encode(), "UTF-8 text"),
        "latin": ("ação\n".encode("latin-1"), "data"),
        "zeros": (bytes(100), "data"),
        "script": (b"#!/usr/bin/env lua\nprint(1)\n", "a script for /usr/bin/env lua"),
        "spaces": (b"#! /bin/sh", "a script for /bin/sh"),
        "image": ((ROOT / os.environ.get("BUILD", "build/pc") / "rom.img").read_bytes()[:5000], "an image of /rom"),
        "wav": (b"RIFF\x24\0\0\0WAVEfmt " + bytes(28), "a WAV sound"),
        "frames": (mp3[tags:], "an MP3 sound"),
        "png": (png, "a PNG picture"),
        "gif": (b"GIF89a\1\0\1\0\0\0\0", "a GIF picture"),
        "jpeg": (b"\xff\xd8\xff\xe0\0\x10JFIF\0", "a JPEG picture"),
        "bmp": (b"BM\x46\0\0\0\0\0\0\0\x36\0\0\0", "a BMP picture"),
        "bm-text": (b"BM is how a text may begin\n", "ASCII text"),
        "gzip": (b"\x1f\x8b\x08\0\0\0\0\0\0\3", "compressed by gzip"),
        "tar": (tar, "a tar archive"),
        "zip": (b"PK\3\4\x14\0", "a zip archive"),
        "other-program": (bytes(elf), f"a program for {'RISC-V' if elf[18] == 243 else 'x86-64'}, 64 bits"),
        "linux": (Path("/proc/self/exe").read_bytes()[:5000], r"a program( or library)? of another system, for .*, 64 bits"),
        "nano-library": (make_library_of_the_nano(), "a library for RISC-V, 32 bits"),
        "short-elf": (b"\x7fELF", "data"),
    }
    for path in sorted(SOUNDS.glob("*.*")):
        what = {".mp3": "an MP3 sound", ".mod": "a MOD module", ".xm": "an XM module", ".mid": "a MIDI song", ".md": "UTF-8 text|ASCII text"}
        kinds[path.name] = (path.read_bytes(), what[path.suffix])
    for name, (data, _) in kinds.items():
        write(computer, name, data)
    return {name: what for name, (_, what) in kinds.items()}


@only_emulator
@not_threads
def test_file(computer):
    kinds = write_kinds(computer)
    says(computer, f"file {' '.join(kinds)}", "".join(rf"{name}: ({what})\n" for name, what in kinds.items()))
    link(computer, "/tmp/link", "ascii")
    link(computer, "/tmp/nowhere", "none")
    kinds = {"link": "a link to ascii", "nowhere": "a link to none", "/": "a folder", "/tmp": "a folder", "/rom/bin": "a folder",
             "/rom/bin/sh": "a program for this computer", "/rom/lib/core.1": "a library for this computer",
             "/proc/1/info": "a database", "/proc/1/signals": "a stream", "/dev/null": "a stream", "/dev/clock": "a database",
             "/dev/screen": "a folder", "/dev/screen/text": "a block"}
    says(computer, f"file {' '.join(kinds)}", "".join(f"{name}: {what}\n" for name, what in kinds.items()))
