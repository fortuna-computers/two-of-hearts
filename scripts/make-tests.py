#!/usr/bin/env python3
"""Makes the files that the PC sends to a kernel, one for each of its tests.

Usage: make-tests.py KERNEL FROM TO   for each FROM/*/x.so writes TO/*/x.test

The file: "2TST", the size of the build's name in 32 bits, that name, and what the kernel gets. The kernel takes
only a test with the name of its own build, here the build ID of KERNEL, as platform_build gives it.
Description: doc/internals/emulator.md, "Tests"."""
import pathlib
import re
import struct
import subprocess
import sys


def read_build(kernel):
    notes = subprocess.run(["readelf", "-n", kernel], capture_output=True, text=True, check=True,
                           env={"LC_ALL": "C", "PATH": "/usr/bin:/bin"}).stdout
    found = re.search(r"Build ID: ([0-9a-f]+)", notes)
    if not found:
        sys.exit(f"{kernel} has no build ID")
    return found[1].encode()


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    build = read_build(sys.argv[1])
    source, target = map(pathlib.Path, sys.argv[2:])
    for file in source.rglob("*.so"):
        to = (target / file.relative_to(source)).with_suffix(".test")
        to.parent.mkdir(parents=True, exist_ok=True)
        to.write_bytes(b"2TST" + struct.pack("<I", len(build)) + build + file.read_bytes())


if __name__ == "__main__":
    main()
