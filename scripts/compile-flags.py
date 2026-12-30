#!/usr/bin/env python3
"""Prints the options with which ESP-IDF compiled a file, for a response file (gcc @FILE).

Usage: compile-flags.py COMPILE_COMMANDS FILE   such as build/nano/os/compile_commands.json kernel/main.c"""
import json
import pathlib
import shlex
import sys


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    wanted = pathlib.Path(sys.argv[2]).resolve()
    for entry in json.loads(pathlib.Path(sys.argv[1]).read_text()):
        if pathlib.Path(entry["file"]).resolve() != wanted:
            continue
        words = shlex.split(entry["command"])
        after_o = {i + 1 for i, word in enumerate(words) if word == "-o"}
        for i, word in enumerate(words):
            if i > 0 and i not in after_o and word not in ("-o", "-c", entry["file"]) \
                    and not word.endswith("riscv32-esp-elf-gcc"):  # after ccache
                print(shlex.quote(word))
        return
    sys.exit(f"{wanted} isn't in {sys.argv[1]}")


if __name__ == "__main__":
    main()
