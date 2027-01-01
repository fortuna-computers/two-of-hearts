"""The names of functions, for where a crash report or `ps N` of kshell has only an address."""
import contextlib
import hashlib
import os
import pathlib
import re
import shutil
import subprocess

from .library import ROOT
from .nano_link import find_tool

OS_ELF = ROOT / "build/nano/os/two-of-hearts.elf"
PROGRAMS = ROOT / "build/nano/programs"
LIBRARIES = ROOT / "build/nano/lib"  # those of /rom/lib
ROM_PROGRAMS = ROOT / "build/nano/bin"  # those of /rom/bin


def describe_position(addr2line, program, position):
    """Such as "crash, bad-read.c:8", for a position in the file of a program, or None if that isn't known."""
    if not addr2line:
        return None
    done = subprocess.run([addr2line, "-sf", "-e", program, position], capture_output=True, text=True)
    names = done.stdout.splitlines()
    if len(names) != 2 or names[0] == "??" or names[1].startswith("??"):
        return None
    return f"{names[0]}, {names[1].partition(' (discriminator')[0]}"


def replace_positions(text, describe):
    """The answer of `ps N`, with "at decode, player.c:12" in place of each "at 0x178" that
    describe(program's name, library's name or None, position) knows, and "at add, numbers.c:12 of numbers.1" in
    place of "at 0x178 of numbers.1". Any other text comes back as it is."""
    program = re.search(r"^name +(.+?)\r?$", text, re.MULTILINE)
    if not program:
        return text

    def change(found):
        place = describe(program[1], found[4], found[2])
        return found[1] + place + (found[3] or "") if place else found[0]

    return re.sub(r"^( +at )(0x[0-9a-f]+)( of (.+?))?(?=\r?$)", change, text, flags=re.MULTILINE)


class EmulatorFunctions:
    """An emulator's `static` functions: Linux gives it only the names of the others."""

    def __init__(self, process):
        """process: its number. It must still be there when a report is explained, and is: a
        crashed emulator waits for whoever is connected to leave."""
        self._folder = pathlib.Path(f"/proc/{process}")
        self._program = None  # as the emulator writes its own path
        self.test = None  # the file of the test that was sent to it, as a library

    def name_place(self, line):
        """A line of the log, as it is: the emulator finds by itself where a program crashed."""
        return line

    def name_positions(self, text):
        """The answer of a command of kshell, with the functions' names in place of the positions of `ps N`."""
        def describe(name, library, position):
            file = self._running_file(library or name)
            return file and describe_position(shutil.which("addr2line"), file, position)

        return replace_positions(text, describe)

    def _running_file(self, name):
        """The file of a program that runs, or of a library in one: the emulator keeps each one open, in memory, under its name. None
        if there is none, or if several of that name differ."""
        link = b"/memfd:" + os.fsencode(name)[:31] + b" (deleted)"  # cut there, as the process's name
        files = []
        try:
            for file in (self._folder / "fd").iterdir():
                with contextlib.suppress(FileNotFoundError):  # closed meanwhile
                    if os.readlink(os.fsencode(file)) == link:
                        files.append(file)
            if len(files) > 1 and len({elf_hash(file) for file in files}) > 1:
                return None
        except OSError:
            return None
        return files[0] if files else None

    def explain(self, line):
        """What to show after this line of a report, as a list of lines."""
        found = re.fullmatch(r"(.+)\(\+(0x[0-9a-f]+)\) \[0x[0-9a-f]+\]", line)
        if not found:
            return []
        try:
            if self._program is None:
                command = (self._folder / "cmdline").read_bytes()
                self._program = command.split(b"\0")[0].decode("utf-8", "replace")
        except OSError as error:
            return [f"    (no name: {error})"]
        if found[1] == self._program:
            # This path is the file that runs, also when another has been built in its place.
            file = self._folder / "exe"
        elif self.test and found[1].startswith("/proc/self/fd/"):
            file = self.test
        else:  # a library
            return []
        done = subprocess.run(["addr2line", "-pfi", "-e", file, found[2]],
                              capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"})
        names = (done.stdout + done.stderr).replace(f"{ROOT}/", "")
        return [f"    {name.strip()}" for name in names.splitlines()]


def elf_hash(elf):
    return hashlib.sha256(elf.read_bytes()).hexdigest() if elf.exists() else ""


class NanoFunctions:
    """The board's report has only addresses, and the hash of its program in the line before them."""

    def __init__(self):
        self._program = None
        self.tests = []  # those that were sent since the start: (first address, end, linked file)

    def name_place(self, line):
        """A line of the log. If it says that a program crashed "in position 0x15e", the same with the
        function and the line there, such as "in crash, bad-read.c:8". In a library " of numbers.1" follows
        both."""
        found = re.search(r" program: ERROR: (\S+) \(\d+\) crashed: .*, in (position (0x[0-9a-f]+))(?: of (\S+))?", line)
        if not found:
            return line
        place = self._describe(found[1], found[4], found[3])
        return f"{line[:found.start(2)]}{place}{line[found.end(2):]}" if place else line

    def name_positions(self, text):
        """The answer of a command of kshell, with the functions' names in place of the positions of `ps N`."""
        return replace_positions(text, self._describe)

    def _describe(self, name, library, position):
        name = re.sub(r"^run-\d+-", "", pathlib.PurePath(name).name)  # of the copy that the tool's run made
        file = PROGRAMS / (library or f"{name}.prog")
        if not file.is_file():
            file = LIBRARIES / library if library else ROM_PROGRAMS / name
        return describe_position(find_tool("addr2line"), file, position) if file.is_file() else None

    def explain(self, line):
        """What to show after this line of a report, as a list of lines."""
        program, self._program = self._program, None
        if found := re.search(r"^thread .*, program ([0-9a-f]+), called from:$", line):
            self._program = found[1]
        if not program:
            return []
        if not elf_hash(OS_ELF).startswith(program):
            return ["(no names: this program isn't the one in build/nano)"]
        addr2line = find_tool("addr2line")
        if not addr2line:
            return ["(no names: they need ESP-IDF)"]
        lines = []
        for address in line.split():
            elf = next((test for start, end, test in self.tests if start <= int(address, 16) < end), OS_ELF)
            done = subprocess.run([addr2line, "-pfiaC", "-e", elf, address], capture_output=True, text=True)
            lines += (done.stdout + done.stderr).replace(f"{ROOT}/", "").splitlines()
        return lines
