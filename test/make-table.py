#!/usr/bin/env python3
"""The list of the kernel's own tests, test/tests.txt, for the two test builds.

Usage: make-table.py [--nano] OUTPUT   writes a C file with their names and functions, the array of
                                       test/build/tests.h
       make-table.py [--nano] --names  prints their names, one on each line, in the list's order
       make-table.py [--nano] --files  prints their files, the same way
       make-table.py --names-threads   as --names, without those with the mark not-threads

Without --nano they are the emulator's: all but those of test/nano. With it, the board's: all but
those with the mark skip. The function of a file is its kernel_main, which the build renames after
the path: test/kshell/line.c has test_kshell_line."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIST = ROOT / "test/tests.txt"
COMMON = ("test/platform", "test/kernel", "test/kshell")  # all their files must be in the list


def read_list(nano):
    """The name, file and marks of each test, for the board or for the emulator."""
    tests = []
    for number, line in enumerate(LIST.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        words = line.rstrip().split(None, 2)
        if len(words) < 2 or not (ROOT / words[1]).is_file():
            sys.exit(f"{LIST}:{number}: not a name and a file: {line}")
        tests.append((words[0], words[1], "".join(words[2:])))
    names = [name for name, _, _ in tests]
    if twice := {name for name in names if names.count(name) > 1}:
        sys.exit(f"{LIST}: more than once: {' '.join(sorted(twice))}")
    listed = {file for _, file, _ in tests}
    for folder in COMMON:
        for path in sorted((ROOT / folder).glob("*.c")):
            if str(path.relative_to(ROOT)) not in listed:
                sys.exit(f"{path.relative_to(ROOT)} isn't in {LIST}")
    return [test for test in tests
            if not (test[2] == "skip" if nano else test[1].startswith("test/nano/"))]


def make_table(tests):
    # What follows a ":" is an argument: one row serves all the names that differ only there.
    functions = {name.partition(":")[0]: re.sub(r"[/-]", "_", file.removesuffix(".c"))
                 for name, file, _ in tests}
    lines = ['#include "build/tests.h"', ""]
    lines += [f"void {function}(void);" for function in dict.fromkeys(functions.values())]
    lines += ["", "const Test tests[] = {"]
    lines += [f'    {{ "{name}", {function} }},' for name, function in functions.items()]
    return "\n".join([*lines, "    { 0, 0 },", "};", ""])


def main():
    arguments = sys.argv[1:]
    nano = arguments[:1] == ["--nano"]
    if len(arguments) != 1 + nano:
        sys.exit(__doc__)
    tests = read_list(nano)
    if arguments[-1] == "--names":
        print("\n".join(name for name, _, _ in tests))
    elif arguments[-1] == "--names-threads":
        print("\n".join(name for name, _, mark in tests if not mark.startswith("not-threads")))
    elif arguments[-1] == "--files":
        print("\n".join(dict.fromkeys(file for _, file, _ in tests)))
    else:
        pathlib.Path(arguments[-1]).write_text(make_table(tests))


if __name__ == "__main__":
    main()
