"""The names of the functions in a crash report, for those that it has only as addresses."""
import os
import pathlib
import re
import subprocess

from .library import ROOT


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
