"""gzip and gunzip of /rom/bin, and tar -z: what they write is read by Python and by Linux's tar, and the other way
round. None of it on the board, where test_smoke of tools.py has one line."""
import gzip
import importlib.util
import io
import random
import re
import subprocess
import tarfile
import time
from pathlib import Path

from pc_link.user_test import check, not_threads, only_emulator, soon


def load(name):
    spec = importlib.util.spec_from_file_location(f"{name}_tests", Path(__file__).with_name(f"{name}.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


shell, tools = load("shell"), load("tools")
says = tools.says
chance = random.Random(845)
WORDS = [bytes(chance.choices(b"abcdefghijklmnopqrstuvwxyz", k=chance.randint(1, 9))) for _ in range(2000)]
TEXT = b" ".join(chance.choices(WORDS, k=60000))[:300000]
CONTENTS = {"empty": b"", "one": b"x", "text": TEXT, "noise": chance.randbytes(300000)}


def names(computer):
    return sorted(entry.name for entry in computer.list("/tmp"))


def wait_piece(computer):
    """Until gzip has begun to write big.gz."""
    limit = time.monotonic() + soon()
    while "big.gz" not in names(computer):
        check(time.monotonic() < limit, "gzip never began")
        time.sleep(0.01)


@only_emulator
@not_threads
def test_both_ways(computer):
    for name, data in CONTENTS.items():
        sizes = []
        for level in (1, 6, 9):
            computer.write_file(f"/tmp/{name}", data)
            says(computer, f"gzip -{level} {name}", "")
            check(names(computer) == [f"{name}.gz"], f"{name} -{level}: {names(computer)}")
            packed = computer.read_file(f"/tmp/{name}.gz")
            check(gzip.decompress(packed) == data, f"{name} -{level}, read by Python")
            sizes.append(len(packed))
            computer.write_file(f"/tmp/{name}.gz", gzip.compress(data, level))
            says(computer, f"gunzip {name}.gz", "")
            check(names(computer) == [name], f"{name} -{level}: {names(computer)}")
            check(computer.read_file(f"/tmp/{name}") == data, f"{name} -{level}, written by Python")
        check(name != "text" or sizes[0] > sizes[1] >= sizes[2], f"the levels: {sizes}")
        says(computer, f"gzip <{name} | gunzip | cmp - {name}; gzip -c {name} | gzip -d | cmp - {name}; rm {name}", "")


@only_emulator
@not_threads
def test_options(computer):
    computer.write_file("/tmp/a", b"text\n")
    computer.write_file("/tmp/b", b"more\n")
    says(computer, "gzip -k a; ls", "a\na.gz\nb\n")
    says(computer, "gzip a", "", 1, rb"gzip: a\.gz: File exists\n")
    says(computer, "echo new >a; gzip -f a; ls; gunzip -c a.gz; ls", "a.gz\nb\nnew\na.gz\nb\n")
    says(computer, "gunzip -k a.gz; gunzip a.gz", "", 1, rb"gunzip: a: File exists\n")
    says(computer, "gzip -df a.gz; cat a", "new\n")
    says(computer, "gzip -c a b | gunzip", "new\nmore\n")
    says(computer, "gzip -c a - <b | gunzip -c -", "new\nmore\n")
    says(computer, "gzip a b none; ls", r"a\.gz\nb\.gz\n", 0, rb"gzip: none: .*\n")
    says(computer, "gzip a.gz none", "", 1, rb"gzip: a\.gz: is already compressed, by its name\ngzip: none: .*\n")
    says(computer, "gunzip a.gz b.gz; mkdir c; gzip c", "", 1, rb"gzip: c: Is a directory\n")
    says(computer, "gunzip a", "", 1, rb"gunzip: a: the name doesn't end with \.gz or \.tgz\n")
    says(computer, "gzip -q a", "", 1, rb"(?s).*usage: gzip .*\n")
    says(computer, "gunzip -q a", "", 1, rb"(?s).*usage: gunzip .*\n")
    says(computer, "gzip -- a; /rom/bin/gunzip ./a.gz; cat a", "new\n")
    says(computer, "gzip <a | gzip -c >b.tgz; gunzip b.tgz; gunzip <b.tar", "new\n")


@only_emulator
@not_threads
def test_date_and_marks(computer):
    says(computer, "echo a >a; chmod 555 a; touch -d 2001-02-03T04:05:06 a; gzip a; ls -l a.gz", r"-r-xr-xr-x .* Feb 03  2001 a\.gz\n")
    says(computer, "gunzip a.gz; ls -l a", r"-r-xr-xr-x .* Feb 03  2001 a\n")
    says(computer, "chmod 755 a", "")  # or nobody can remove it


@only_emulator
@not_threads
def test_bad_files(computer):
    """The file stays, and nothing else."""
    packed = gzip.compress(TEXT)
    wrong = bytearray(packed)
    wrong[len(wrong) // 2] ^= 0x55
    checksum = bytearray(packed)
    checksum[-8] ^= 1
    for what, data in {"damaged": wrong, "checksum": checksum, "cut": packed[:-1000], "no checksum": packed[:-8], "start": packed[:5], "header": packed[:10],
                       "text": b"only text\n", "empty": b""}.items():
        computer.write_file("/tmp/a.gz", bytes(data))
        for line in ("gunzip a.gz", "gunzip -f a.gz", "gunzip <a.gz >/dev/null"):
            _, result, error = tools.run_here(computer, line)
            check(result == 1 and error.startswith(b"gunzip: ") and error.count(b"\n") == 1, f"{what}, {line}: {result} {error}")
            check(names(computer) == ["a.gz"], f"{what}, {line}: {names(computer)}")
    computer.write_file("/tmp/a.gz", b"only text\n")
    says(computer, "gunzip -cf a.gz", "only text\n")
    computer.write_file("/tmp/a.gz", gzip.compress(b"one\n") + gzip.compress(b"two\n"))
    says(computer, "gunzip a.gz; cat a; rm a", "one\ntwo\n")


@only_emulator
@not_threads
def test_no_reader(computer):
    computer.write_file("/tmp/a", CONTENTS["noise"])
    says(computer, "gzip -c a | true; gzip a; gunzip -c a.gz | true; ls", r"a\.gz\n")


@only_emulator
@not_threads
def test_stopped(computer):
    """Half a file doesn't stay, and the old one does."""
    big = chance.randbytes(1 << 20).hex().encode() * 12
    computer.write_file("/tmp/big", big)
    with shell.terminal(computer) as t:
        t.type("/rom/bin/gzip -c big\r")
        t.wait("gzip: compressed data isn't written to a terminal without -f\r\n")
        t.type("/rom/bin/gzip -9 big\r")
        wait_piece(computer)
        t.type("\x03")
        t.wait("^C\r\n")
        t.wait_line("")
    check("big.gz" not in names(computer), names(computer))
    program = computer.start_program("/rom/bin/gzip", "-9", "big", folder="/tmp", env=tools.VARIABLES)
    wait_piece(computer)
    program.ask_to_stop()
    check(program.wait(soon()).how == "stopped", "stopped")
    check("big.gz" not in names(computer), names(computer))
    check(computer.read_file("/tmp/big") == big, "the old one")


@only_emulator
@not_threads
def test_tar(computer):
    same = "; ".join(f"cmp {{0}}/{name} old/{name}" for name in CONTENTS)
    computer.make_folder("/tmp/t")
    for name, data in CONTENTS.items():
        computer.write_file(f"/tmp/t/{name}", data)
    says(computer, "tar -czf t.tgz t; mv t old; tar -tzf t.tgz | sort", "t\nt/empty\nt/noise\nt/one\nt/text\n")
    says(computer, "tar -xzf t.tgz; " + same.format("t"), "")
    packed = computer.read_file("/tmp/t.tgz")
    there = subprocess.run(["tar", "-xzOf", "-", "t/text", "t/noise"], input=packed, capture_output=True, check=True).stdout
    check(sorted((there[:300000], there[300000:])) == sorted((CONTENTS["text"], CONTENTS["noise"])), "read by Linux")
    made = io.BytesIO()
    with tarfile.open(fileobj=made, mode="w:gz") as archive:
        for name, data in CONTENTS.items():
            entry = tarfile.TarInfo(f"there/{name}")
            entry.size = len(data)
            archive.addfile(entry, io.BytesIO(data))
    computer.write_file("/tmp/there.tgz", made.getvalue())
    says(computer, "tar -xzf there.tgz; " + same.format("there"), "")
    says(computer, "gunzip there.tgz; tar -tf there.tar | wc -l", "4\n")
    # Nothing is left behind, whoever of the two fails. With -cdf, as tar starts it, gzip passes on what isn't compressed.
    for data in (packed[:200000], packed[:1000] + bytes(1000) + packed[2000:], b"only text\n"):
        computer.write_file("/tmp/bad.tgz", data)
        says(computer, "ls /proc | wc -l >before; tar -xzf bad.tgz 2>errors; echo $?; ls /proc | wc -l | cmp before -", "1\n")
        errors = computer.read_file("/tmp/errors")
        check(re.fullmatch(rb"((gzip|tar): .*\n)+", errors), errors)
