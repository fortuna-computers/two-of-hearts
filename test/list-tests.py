#!/usr/bin/env python3
"""The list of the kernel's own tests, test/tests.txt. Fails if the list is wrong or a file is missing there.

Usage: list-tests.py [--nano] --names  prints their names, one on each line, in the list's order
       list-tests.py [--nano] --files  prints their files, the same way
       list-tests.py --names-threads   as --names, without those with the mark not-threads

Without --nano they are the emulator's: all but those of test/nano. With it, those that the board's build
needs: all with the mark board, by-name or by-hand."""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIST = ROOT / "test/tests.txt"
PLACES = ("board", "by-name", "by-hand")  # the marks of those that are built for the board
COMMON = ("test/platform", "test/kernel", "test/kshell")  # all their files must be in the list


def find_place(where, file, marks):
    """The one of PLACES among its marks, or None: then it runs only in the emulator."""
    words = marks.removeprefix("not-threads").split()
    if words and words[0] in PLACES:
        return words[0]
    if words:
        sys.exit(f"{where}: '{words[0]}' without one of these before it: {' '.join(PLACES)}")
    if file.startswith("test/nano/"):
        sys.exit(f"{where}: {file} can't run in the emulator, so it needs one of these marks: {' '.join(PLACES)}")
    return None


def read_list(nano):
    """The name, file and marks of each test, for the board or for the emulator."""
    tests, places = [], {}
    for number, line in enumerate(LIST.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        words = line.rstrip().split(None, 2)
        if len(words) < 2 or not (ROOT / words[1]).is_file():
            sys.exit(f"{LIST}:{number}: not a name and a file: {line}")
        tests.append((words[0], words[1], "".join(words[2:])))
        places[words[0]] = find_place(f"{LIST}:{number}", *tests[-1][1:])
    names = [name for name, _, _ in tests]
    if twice := {name for name in names if names.count(name) > 1}:
        sys.exit(f"{LIST}: more than once: {' '.join(sorted(twice))}")
    listed = {file for _, file, _ in tests}
    for folder in COMMON:
        for path in sorted((ROOT / folder).glob("*.c")):
            if str(path.relative_to(ROOT)) not in listed:
                sys.exit(f"{path.relative_to(ROOT)} isn't in {LIST}")
    if nano:
        return [test for test in tests if places[test[0]]]
    return [test for test in tests if not test[1].startswith("test/nano/")]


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
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
