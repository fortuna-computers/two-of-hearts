#!/usr/bin/env python3
"""Puts the test programs and libraries that a test for the board uses inside it, since the board has no other copy.

Usage: embed-programs.py OBJECT PROGRAMS OUTPUT   writes the assembly file OUTPUT, for test/nano/program-file.c

OBJECT is the test, compiled. A program of the folder PROGRAMS is used if a text of the test is its
name, or ends with it. A library is a file such as numbers.1, whose name is all of that."""
import pathlib
import sys


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    test = pathlib.Path(sys.argv[1]).read_bytes()
    folder = pathlib.Path(sys.argv[2])
    files = {file.stem: file for file in folder.glob("*.prog")} | {file.name: file for file in folder.glob("*.[0-9]*")}
    used = [(name, file) for name, file in sorted(files.items()) if name.encode() + b"\0" in test]
    lines = ['.section .programs, "a"', ".global test_programs", ".balign 4", "test_programs:"]
    lines += [f".word name{i}, start{i}, end{i}" for i in range(len(used))]
    lines += [".word 0, 0, 0"]
    for i, (name, file) in enumerate(used):
        lines += [f'name{i}: .asciz "{name}"', ".balign 16", f'start{i}: .incbin "{file}"', f"end{i}:"]
    pathlib.Path(sys.argv[3]).write_text("\n".join([*lines, ""]))


if __name__ == "__main__":
    main()
