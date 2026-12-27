#!/usr/bin/env python3
"""The list of the kernel's own tests, test/tests.txt, for the build.

Usage: make-table.py OUTPUT   writes a C file with their names and functions, the array of
                              test/build/tests.h
       make-table.py --names  prints their names, one on each line, in the list's order

Those of test/nano, only for the board, are left out. The function of a file is its kernel_main, which
the build renames after the path: test/kshell/line.c has test_kshell_line."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIST = ROOT / "test/tests.txt"
COMMON = ("test/platform", "test/kernel", "test/kshell")  # all their files must be in the list


def read_list():
    """The name and file of each test."""
    tests = []
    for number, line in enumerate(LIST.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        words = line.split(None, 2)
        if len(words) < 2 or not (ROOT / words[1]).is_file():
            sys.exit(f"{LIST}:{number}: not a name and a file: {line}")
        tests.append(tuple(words[:2]))
    names = [name for name, _ in tests]
    if twice := {name for name in names if names.count(name) > 1}:
        sys.exit(f"{LIST}: more than once: {' '.join(sorted(twice))}")
    listed = {file for _, file in tests}
    for folder in COMMON:
        for path in sorted((ROOT / folder).glob("*.c")):
            if str(path.relative_to(ROOT)) not in listed:
                sys.exit(f"{path.relative_to(ROOT)} isn't in {LIST}")
    return [(name, file) for name, file in tests if not file.startswith("test/nano/")]


def make_table(tests):
    # What follows a ":" is an argument: one row serves all the names that differ only there.
    functions = {name.partition(":")[0]: re.sub(r"[/-]", "_", file.removesuffix(".c"))
                 for name, file in tests}
    lines = ['#include "build/tests.h"', ""]
    lines += [f"void {function}(void);" for function in dict.fromkeys(functions.values())]
    lines += ["", "const Test tests[] = {"]
    lines += [f'    {{ "{name}", {function} }},' for name, function in functions.items()]
    return "\n".join([*lines, "    { 0, 0 },", "};", ""])


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    tests = read_list()
    if sys.argv[1] == "--names":
        print("\n".join(name for name, _ in tests))
    else:
        pathlib.Path(sys.argv[1]).write_text(make_table(tests))


if __name__ == "__main__":
    main()
