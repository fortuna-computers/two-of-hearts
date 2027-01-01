#!/usr/bin/env python3
"""The commands ls, cp and rm of scripts/pc-link.py, with real emulators: two whose card is a folder of the
PC, which the test can look into, and one with a small card that fills up.

BUILD is the folder with the compiled emulator. All else is in temporary folders."""
import os
import pathlib
import pty
import random
import signal
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from pc_link import WRITE, Emulator  # noqa: E402

TOOL = ROOT / "scripts/pc-link.py"
BUILD = pathlib.Path(os.environ.get("BUILD", "build/pc")).resolve()
SOON_S = 60
LARGE = 48 * 1024 * 1024  # long enough for a Ctrl-C in the middle

failures = 0


def check(condition, what):
    global failures
    if not condition:
        failures += 1
        print(f"line {sys._getframe(1).f_lineno}: failed: {what}", flush=True)


class Computer:
    """An emulator, which stays while each command of the tool joins it."""

    def __init__(self, tmp, name, *options):
        self.folder, self.here = tmp / name, tmp / f"{name}-pc"
        self.here.mkdir()
        self.emulator = Emulator.start(BUILD / "emulator", self.folder,
                                       ["--no-net-clock", "--no-init", "--rom", BUILD / "test/kernel/rom.img", *options], seconds=SOON_S)
        self.emulator.wait_log("fs: sd: mounted", seconds=SOON_S)
        self.emulator.wait_log("kernel: started", seconds=SOON_S)
        self.emulator.link.close()

    def begin(self, *words, **options):
        return subprocess.Popen([TOOL, "--dir", self.folder, *words], cwd=self.here, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, **options)

    def run(self, status, *words):
        """The output, or the errors if the status isn't 0. The other must be empty."""
        tool = self.begin(*words)
        output, errors = tool.communicate(timeout=SOON_S)
        check(tool.returncode == status, f"{words}: ended with {tool.returncode}: {output}{errors}")
        wanted, other = (errors, output) if status else (output, errors)
        check(not other, f"{words}: {other}")
        return wanted

    def expect(self, status, text, *words):
        found = self.run(status, *words)
        check(found == text, f"{words}: {found!r} and not {text!r}")


def wait_for(find):
    limit = time.monotonic() + SOON_S
    while not (found := find()):
        assert time.monotonic() < limit, "nothing came"
        time.sleep(0.002)
    return found


def tree(folder):
    """What is in it: the contents of the files, and None for folders."""
    return {str(path.relative_to(folder)): None if path.is_dir() else path.read_bytes()
            for path in folder.rglob("*")}


def test_files(computer):
    here = computer.here
    data = random.randbytes(300_001)
    (here / "song é.mp3").write_bytes(data)
    (here / "empty").touch()
    computer.expect(0, "", "ls", "/tmp")
    computer.expect(0, "", "cp", "song é.mp3", "empty", ":/tmp")
    computer.expect(0, "empty\nsong é.mp3\n", "ls", ":/tmp/")
    computer.expect(0, "", "cp", ":/tmp/song é.mp3", "back")
    check((here / "back").read_bytes() == data, "there and back")
    computer.expect(0, "", "cp", ":/tmp/empty", "back")
    check((here / "back").read_bytes() == b"", "replaced on the PC")
    computer.expect(0, "", "cp", "empty", ":/tmp/song é.mp3")
    computer.expect(0, "", "cp", ":/tmp/song é.mp3", ".")
    check((here / "song é.mp3").read_bytes() == b"", "replaced on the computer")

    (here / "tool").write_text("a program")
    (here / "tool").chmod(0o755)
    computer.expect(0, "", "cp", "tool", ":/sd/")
    line = computer.run(0, "ls", "-l", "/sd/tool")
    check(line.startswith("file      9  20") and line.endswith("  tool  (executable)\n"), line)
    computer.expect(0, "", "cp", ":/sd/tool", ":/tmp/copy")  # the kernel does it
    computer.expect(0, "", "cp", ":/tmp/copy", "copy")
    check(os.access(here / "copy", os.X_OK) and not os.access(here / "back", os.X_OK), "the mark")
    computer.expect(0, "", "cp", "empty", ":/sd/tool")
    check("executable" not in computer.run(0, "ls", "-l", "/sd/tool"), "the mark of the new one")

    computer.expect(0, "", "rm", "/tmp/copy", ":/tmp/empty", "/tmp/song é.mp3", "/sd/tool")
    computer.expect(0, "", "ls", "/tmp")


def test_errors(computer):
    here = computer.here
    (here / "a").write_text("a")
    (here / "b?").write_text("b")
    (here / "folder").mkdir()
    os.mkfifo(here / "pipe")
    check("no path is of the computer" in computer.run(2, "cp", "a", "b"), "no colon")
    check("usage:" in computer.run(2, "cp", ":/tmp/a"), "only one path")
    computer.expect(1, "tmp: a path of the computer begins with /\n", "ls", "tmp")
    computer.expect(1, "/tmp/none: no such file or folder\n", "ls", "/tmp/none")
    computer.expect(1, "/tmp/none: no such file or folder\n", "rm", "/tmp/none")
    computer.expect(1, "none: no such file or folder\n", "cp", "none", ":/tmp")
    computer.expect(1, ":/tmp/none: no such file or folder\n", "cp", ":/tmp/none", ".")
    computer.expect(1, ":/tmp/none: no such file or folder\n", "cp", ":/tmp/none", ":/tmp/other")
    computer.expect(1, ":/tmp/none/: no such folder\n", "cp", "a", ":/tmp/none/")
    computer.expect(1, ":/tmp/none: no such folder\n", "cp", "a", "b?", ":/tmp/none")
    computer.expect(1, ":/tmp/none/x: no such file or folder\n", "cp", "a", ":/tmp/none/x")
    computer.expect(1, ":/rom/a: read-only\n", "cp", "a", ":/rom")
    computer.expect(1, "folder: a folder, which needs -r\n", "cp", "folder", ":/tmp")
    computer.expect(1, "pipe: skipped: neither a file nor a folder\n", "cp", "pipe", ":/tmp")
    computer.expect(1, ":/dev/log: skipped: neither a file nor a folder\n", "cp", ":/dev/log", ".")
    computer.expect(1, "/sd: can't be removed, so nothing in it was\n", "rm", "-r", "/sd")
    # The others go on.
    computer.expect(1, "pipe: skipped: neither a file nor a folder\n:/sd/b?: bad name\n",
                    "cp", "pipe", "b?", "a", ":/sd")
    computer.expect(0, "a\n", "ls", "/sd")
    computer.expect(0, "", "cp", "b?", ":/tmp")
    computer.expect(1, "/tmp/b?/x: not a folder\n", "ls", "/tmp/b?/x")
    computer.expect(0, "", "rm", "/sd/a", "/tmp/b?")
    check("log" in computer.run(0, "ls", "/dev"), "the devices")
    check(computer.run(0, "ls", "-l", "/dev/log").startswith("stream "), "the type of a device")


def test_folders(computer):
    here = computer.here
    photos = here / "photos"
    (photos / "with spaces/and empty").mkdir(parents=True)
    for i in range(200):
        (photos / "with spaces" / f"photo {i:03} ~é.jpg").write_bytes(random.randbytes(i * 50))
    (photos / "first").write_text("first")
    wanted = tree(photos)
    computer.expect(0, "", "cp", "-r", "photos", ":/sd/")
    check(tree(computer.folder / "sd/photos") == wanted, "on the card")
    computer.expect(0, "first\nwith spaces/\n", "ls", "/sd/photos")
    computer.expect(0, "", "cp", "-r", ":/sd/photos", "again")  # a new name
    check(tree(here / "again") == wanted, "back")

    # Joined with what is there.
    more = here / "more/photos"
    (more / "new").mkdir(parents=True)
    (more / "first").write_text("other")
    computer.expect(0, "", "cp", "-r", "more/photos", ":/sd")
    wanted |= {"new": None, "first": b"other"}
    check(tree(computer.folder / "sd/photos") == wanted, "joined")
    computer.expect(0, "", "cp", "-r", ":/sd/photos/.", "again")
    check(tree(here / "again") == wanted, "joined on the PC")
    computer.expect(0, "", "cp", "-r", ":/sd/photos/new", ":/tmp")  # the kernel, which joins nothing
    computer.expect(0, "", "cp", "-r", ":/sd/photos/with spaces/and empty", ":/tmp/new")
    computer.expect(1, ":/sd/photos/new to :/tmp/new: folder not empty\n",
                    "cp", "-r", ":/sd/photos/new", ":/tmp")
    computer.expect(0, "", "rm", "-r", "/tmp/new")

    computer.expect(1, "/sd/photos: a folder, which needs -r\n", "rm", "/sd/photos")
    computer.expect(0, "", "rm", "-r", "/sd/photos")
    computer.expect(0, "", "ls", "/sd")

    # A folder that can't be made is one error for all that is in it.
    (here / "bad/b?/c").mkdir(parents=True)
    (here / "bad/b?/file").touch()
    (here / "bad/good").touch()
    computer.expect(1, ":/sd/bad/b?: bad name\n", "cp", "-r", "bad", ":/sd")
    computer.expect(0, "good\n", "ls", "/sd/bad")
    computer.expect(0, "", "rm", "-r", "/sd/bad")


def test_links(computer):
    here = computer.here
    links = here / "links"
    links.mkdir()
    (links / "file").write_text("text")
    (links / "to file").symlink_to("file")
    (links / "to nothing").symlink_to("nothing")
    (links / "circle").symlink_to(".")
    computer.expect(1, "links/circle: skipped: a link to a folder that it is in\n"
                    "links/to nothing: no such file or folder\n", "cp", "-r", "links", ":/tmp")
    computer.expect(0, "file\nto file\n", "ls", "/tmp/links")
    with Emulator.join(computer.folder, SOON_S) as joined, joined.open_database("/tmp/links", WRITE) as names:
        del names["to file"]
        for name, to in (("folder", "/sd/there"), ("to file", "file"), ("up", "../links"), ("nothing", "none"),
                         ("self", "self")):
            names[name] = {}
            names[f"{name}/type"] = "link"
            names[f"{name}/to"] = to
        joined.make_folder("/sd/there")
        joined.write_file("/sd/there/x", b"x")
    computer.expect(0, "file\nfolder -> /sd/there\nnothing -> none\nself -> self\nto file -> file\nup -> ../links\n",
                    "ls", "/tmp/links")
    computer.expect(0, "x\n", "ls", "/tmp/links/folder")
    computer.expect(0, "nothing -> none\n", "ls", "/tmp/links/nothing")
    computer.expect(0, "self -> self\n", "ls", "/tmp/links/self")
    computer.expect(1, ":/tmp/links/nothing: no such file or folder\n:/tmp/links/self: too many links\n"
                    ":/tmp/links/up: skipped: a link to a folder that it is in\n",
                    "cp", "-r", ":/tmp/links", "followed")
    check(tree(here / "followed") == {"file": b"text", "to file": b"text", "folder": None, "folder/x": b"x"},
          tree(here / "followed"))
    computer.expect(0, "", "rm", "-r", "/tmp/links")
    computer.expect(0, "x\n", "ls", "/sd/there")  # only the link went
    computer.expect(0, "", "rm", "-r", "/sd/there")


def find_copying(folder):
    try:
        return [path for path in folder.iterdir() if ".copying" in path.name and path.stat().st_size]
    except FileNotFoundError:  # it got its name between the two
        return []


def test_ctrl_c(computer):
    here, card = computer.here, computer.folder / "sd"
    with open(here / "large", "wb") as file:
        file.truncate(LARGE)
    with open(card / "large", "wb") as file:
        file.truncate(LARGE)
    (card / "old").write_text("old")
    (here / "old").write_text("old")
    for words, folder in ((("large", ":/sd/old"), card), ((":/sd/large", "old"), here)):
        tool = computer.begin("cp", *words)
        wait_for(lambda: find_copying(folder) or tool.poll() is not None)
        tool.send_signal(signal.SIGINT)
        output, errors = tool.communicate(timeout=SOON_S)
        check(tool.returncode == 130 and not output + errors, f"{words}: {tool.returncode}, {output}{errors}")
        check(not list(folder.glob("*.copying*")), f"{words}: a part is left")
        check((folder / "old").read_text() == "old", f"{words}: the old one is whole")
    for path in (here / "large", card / "large", card / "old"):
        path.unlink()


def test_leftover(computer):
    """A part that a power cut left isn't touched, and doesn't get in the way."""
    (computer.here / "new").write_text("new")
    (computer.folder / "sd/new.copying").write_text("left")
    computer.expect(0, "", "cp", "new", ":/sd")
    computer.expect(0, "new\nnew.copying\n", "ls", "/sd")
    long = "é" * 127
    (computer.here / long).write_text("long")
    computer.expect(0, "", "cp", long, ":/sd")
    check((computer.folder / "sd" / long).read_text() == "long", "the longest name")
    computer.expect(0, "", "rm", f"/sd/{long}", "/sd/new", "/sd/new.copying")


def test_progress(computer):
    with open(computer.here / "large", "wb") as file:
        file.truncate(LARGE * 4)
    user, terminal = pty.openpty()
    tool = subprocess.Popen([TOOL, "--dir", computer.folder, "cp", "large", ":/sd"], cwd=computer.here,
                            stdin=terminal, stdout=terminal, stderr=terminal)
    os.close(terminal)
    shown, asked = b"", False
    try:
        while piece := os.read(user, 4096):
            shown += piece
            if b"KB/s" in shown and not asked:  # one Ctrl-C: a second one stops at once
                tool.send_signal(signal.SIGINT)
                asked = True
    except OSError:  # the tool ended
        pass
    os.close(user)
    check(tool.wait(SOON_S) == 130 and shown.startswith(b"\rlarge  ") and b"%  " in shown and
          shown.endswith(b"\r\x1b[K"), shown)
    left = list((computer.folder / "sd").glob("*.copying*"))
    check(not left, left)
    (computer.here / "large").unlink()


def test_full_card(computer):
    here = computer.here
    (here / "many").mkdir()
    (here / "many/1 large").write_bytes(bytes(2 * 1024 * 1024))
    (here / "many/2 small").write_text("small")
    computer.expect(1, ":/sd/many/1 large: no space left\n", "cp", "-r", "many", ":/sd")
    computer.expect(0, "2 small\n", "ls", "/sd/many")
    computer.expect(1, ":/sd/x: no space left\n", "cp", "many/1 large", ":/sd/x")
    computer.expect(0, "many/\n", "ls", "/sd")


def guard(test, *arguments):
    global failures
    began = time.monotonic()
    try:
        test(*arguments)
        print(f"{test.__name__}: {time.monotonic() - began:.1f} s")
    except BaseException as error:
        failures += 1
        print(f"{test.__name__}: {type(error).__name__}: {error}", flush=True)


def with_folder(tmp, *tests):
    computer = Computer(tmp, tests[0].__name__)
    try:
        for test in tests:
            guard(test, computer)
    finally:
        computer.emulator.close()


def with_small_card(tmp):
    card = tmp / "card.img"
    with open(card, "wb") as file:
        file.truncate(1024 * 1024)
    subprocess.run(["mkfs.fat", card], check=True, stdout=subprocess.DEVNULL,
                   env={**os.environ, "PATH": f"{os.environ['PATH']}:/usr/sbin:/sbin"})
    computer = Computer(tmp, "small", "--card", card)
    try:
        test_full_card(computer)
    finally:
        computer.emulator.close()


def main():
    signal.signal(signal.SIGINT, signal.default_int_handler)  # run.sh starts all with it ignored
    with tempfile.TemporaryDirectory() as tmp:
        os.environ["XDG_RUNTIME_DIR"] = tmp
        if library := os.environ.get("PC_LINK_LIBRARY"):  # the tool runs in another folder
            os.environ["PC_LINK_LIBRARY"] = os.path.abspath(library)
        tmp = pathlib.Path(tmp)
        threads = [threading.Thread(target=guard, args=arguments) for arguments in (
            (with_folder, tmp, test_files, test_errors, test_ctrl_c, test_leftover, test_progress),
            (with_folder, tmp, test_folders, test_links),
            (with_small_card, tmp))]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
    print("RESULT: failed" if failures else "RESULT: ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
