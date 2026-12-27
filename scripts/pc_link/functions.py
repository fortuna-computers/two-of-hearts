"""The names of the functions in a crash report, for those that it has only as addresses."""
import hashlib
import os
import pathlib
import re
import shutil
import subprocess

from .library import ROOT

OS_ELF = ROOT / "build/nano/os/two-of-hearts.elf"
TESTS_ELF = ROOT / "build/nano/tests/two-of-hearts-tests.elf"


class EmulatorFunctions:
    """An emulator's `static` functions: Linux gives it only the names of the others."""

    def __init__(self, process):
        """process: its number. It must still be there when a report is explained, and is: a
        crashed emulator waits for whoever is connected to leave."""
        self._folder = pathlib.Path(f"/proc/{process}")
        self._program = None  # as the emulator writes its own path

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
        if found[1] != self._program:  # a library
            return []
        # This path is the file that runs, also when another has been built in its place.
        done = subprocess.run(["addr2line", "-pfi", "-e", self._folder / "exe", found[2]],
                              capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"})
        names = (done.stdout + done.stderr).replace(f"{ROOT}/", "")
        return [f"    {name.strip()}" for name in names.splitlines()]


def elf_hash(elf):
    return hashlib.sha256(elf.read_bytes()).hexdigest() if elf.exists() else ""


def _find_addr2line():
    """For the Nano: from ESP-IDF, which may not be loaded in this shell. None without it."""
    name = "riscv32-esp-elf-addr2line"
    tools = pathlib.Path(os.environ.get("IDF_TOOLS_PATH") or "~/.espressif").expanduser()
    installed = sorted(tools.glob(f"tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/{name}"))
    return shutil.which(name) or (str(installed[-1]) if installed else None)


class NanoFunctions:
    """The board's report has only addresses, and the hash of its program in the line before them."""

    def __init__(self):
        self._program = None

    def explain(self, line):
        """What to show after this line of a report, as a list of lines."""
        program, self._program = self._program, None
        if found := re.search(r"^thread .*, program ([0-9a-f]+), called from:$", line):
            self._program = found[1]
        if not program:
            return []
        elf = next((e for e in (OS_ELF, TESTS_ELF) if elf_hash(e).startswith(program)), None)
        if not elf:
            return ["(no names: this program isn't the one in build/nano)"]
        addr2line = _find_addr2line()
        if not addr2line:
            return ["(no names: they need ESP-IDF)"]
        done = subprocess.run([addr2line, "-pfiaC", "-e", elf, *line.split()],
                              capture_output=True, text=True)
        return (done.stdout + done.stderr).replace(f"{ROOT}/", "").splitlines()
