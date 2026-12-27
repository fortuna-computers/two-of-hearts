#!/usr/bin/env python3
"""Packs a folder into the image of /rom, or shows what an image has.

Usage: make-rom.py --version TEXT [--max-size BYTES] [--header FILE] FOLDER IMAGE
       make-rom.py --version-from FILE [...] FOLDER IMAGE
       make-rom.py --list IMAGE
  --version   the version of the build, which the kernel compares with its own
  --version-from  takes it from the version.h that the Makefile writes
  --max-size  refuses to make a larger image
  --header    also writes a C header with the image's checksum, ROM_TABLE_CRC, so that a program
              can be built for one image
  --list      checks an image and prints its files

The Makefile and platform/nano/kernel.cmake call it. The format is described in doc/internals/rom.md, and kernel/rom.c reads it.
"""
import argparse
import datetime
import os
import re
import stat
import struct
import sys
import zlib

MAGIC = b"2ROM"
FORMAT = 1
HEADER = struct.Struct("<4s5I36s")  # and the CRC of the table
CRC = struct.Struct("<I")
ENTRY = struct.Struct("<qIIIBB2x")
HEADER_SIZE = HEADER.size + CRC.size

FILE, FOLDER, LINK = range(3)
TYPE_NAMES = ["file", "folder", "link"]
NAME_MAX_UNITS = 255  # in UTF-16, as in the kernel's other volumes
TARGET_MAX = 1023


class Refused(Exception):
    """The image can't be made or read, and why."""


class Entry:
    def __init__(self, path, name):
        self.path = path  # bytes, as Linux has it
        self.name = name  # bytes, UTF-8
        self.content = b""
        self.start = self.size = 0
        self.executable = False
        # Only the folder that was given may be behind a link.
        info = os.lstat(path) if name else os.stat(path)
        self.changed = info.st_mtime_ns // 1000
        if stat.S_ISDIR(info.st_mode):
            self.type = FOLDER
        elif stat.S_ISLNK(info.st_mode):
            self.type = LINK
            self.content = os.readlink(path)
            if len(self.content) > TARGET_MAX:
                raise Refused(f"{shown(path)}: the link's target has more than {TARGET_MAX} bytes")
        elif stat.S_ISREG(info.st_mode):
            self.type = FILE
            self.executable = bool(info.st_mode & stat.S_IXUSR)
            with open(path, "rb") as file:
                self.content = file.read()
        else:
            raise Refused(f"{shown(path)}: not a file, a folder or a link")


def shown(path):
    return path.decode("utf-8", "backslashreplace")


def check_name(path, name):
    try:
        text = name.decode("utf-8")
    except UnicodeDecodeError:
        raise Refused(f"{shown(path)}: its name isn't UTF-8") from None
    if len(text.encode("utf-16-le")) // 2 > NAME_MAX_UNITS:
        raise Refused(f"{shown(path)}: its name has more than {NAME_MAX_UNITS} characters")


def read_folder(folder):
    """All the entries, in the image's order: the children of each folder are together, sorted."""
    entries = [Entry(folder, b"")]
    if entries[0].type != FOLDER:
        raise Refused(f"{shown(folder)}: not a folder")
    for parent in entries:  # it grows meanwhile
        if parent.type != FOLDER:
            continue
        names = sorted(name for name in os.listdir(parent.path) if not name.startswith(b"."))
        parent.start, parent.size = len(entries), len(names)
        for name in names:
            path = os.path.join(parent.path, name)
            check_name(path, name)
            entries.append(Entry(path, name))
    return entries


def make_image(entries, version):
    names = b"".join(entry.name + b"\0" for entry in entries)
    contents_start = HEADER_SIZE + ENTRY.size * len(entries) + len(names)
    contents = bytearray()
    table = bytearray()
    name_start = 0
    for entry in entries:
        if entry.type != FOLDER:
            contents += bytes(-(contents_start + len(contents)) % 4)
            entry.start, entry.size = contents_start + len(contents), len(entry.content)
            contents += entry.content
        table += ENTRY.pack(entry.changed, name_start, entry.start, entry.size, entry.type,
                            entry.executable)
        name_start += len(entry.name) + 1
    table += names
    # At most 35 bytes, so that a zero always ends it.
    header = HEADER.pack(MAGIC, FORMAT, contents_start + len(contents), len(entries), len(names),
                         zlib.crc32(contents), version.encode()[:35])
    return header + CRC.pack(zlib.crc32(header + table)) + table + contents


def read_version(path):
    with open(path, encoding="utf-8") as file:
        found = re.search(r'^#define VERSION "(.+)"$', file.read(), re.MULTILINE)
    if not found:
        raise Refused(f"{path}: has no VERSION")
    return found[1]


def make_header(image):
    crc, = CRC.unpack_from(image, HEADER.size)
    return f"/* Made by make-rom.py. */\n#define ROM_TABLE_CRC 0x{crc:08x}u\n".encode()


def write_if_changed(path, content):
    try:
        with open(path, "rb") as file:
            if file.read() == content:
                return
    except FileNotFoundError:
        pass
    # An emulator may be reading the old one: it keeps it.
    temporary = f"{path}.{os.getpid()}.tmp"
    try:
        with open(temporary, "wb") as file:
            file.write(content)
        os.replace(temporary, path)
    except OSError:
        if os.path.exists(temporary):
            os.remove(temporary)
        raise


def list_image(path):
    with open(path, "rb") as file:
        image = file.read()
    if len(image) < HEADER_SIZE or image[:4] != MAGIC:
        raise Refused(f"{path}: not an image of /rom")
    _, number, size, count, names_size, contents_crc, version = HEADER.unpack_from(image)
    if number != FORMAT:
        raise Refused(f"{path}: its format is {number}, and this script knows only {FORMAT}")
    names_start = HEADER_SIZE + ENTRY.size * count
    contents_start = names_start + names_size
    if size != len(image) or contents_start > size:
        raise Refused(f"{path}: damaged: it has {len(image)} bytes, and its header says {size}")
    table_crc, = CRC.unpack_from(image, HEADER.size)
    if zlib.crc32(image[:HEADER.size] + image[HEADER_SIZE:contents_start]) != table_crc:
        raise Refused(f"{path}: its table is damaged")
    if zlib.crc32(image[contents_start:]) != contents_crc:
        raise Refused(f"{path}: the content of its files is damaged")

    entries = [ENTRY.unpack_from(image, HEADER_SIZE + ENTRY.size * i) for i in range(count)]
    print(f"version {version.rstrip(bytes(1)).decode()}, {size} bytes, "
          f"{count - 1} file{'' if count == 2 else 's'}")

    def show(folder, above):
        _, _, first, children, _, _ = entries[folder]
        for i in range(first, first + children):
            changed, name, start, length, kind, executable = entries[i]
            name = image[names_start + name:].split(b"\0", 1)[0].decode()
            date = datetime.datetime(1970, 1, 1) + datetime.timedelta(microseconds=changed)
            details = " executable" if executable else ""
            if kind == LINK:
                details = " -> " + shown(image[start:start + length])
            print(f"{TYPE_NAMES[kind]:6} {length:9} {date:%Y-%m-%d %H:%M:%S} {above}{name}{details}")
            if kind == FOLDER:
                show(i, f"{above}{name}/")

    show(0, "")


def main():
    parser = argparse.ArgumentParser(description="Packs a folder into the image of /rom.")
    parser.add_argument("--version")
    parser.add_argument("--version-from", metavar="FILE")
    parser.add_argument("--max-size", type=lambda text: int(text, 0))  # IDF gives it in hex
    parser.add_argument("--header", metavar="FILE")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("paths", nargs="+", metavar="FOLDER IMAGE")
    options = parser.parse_args()
    versions = bool(options.version) + bool(options.version_from)
    if (len(options.paths), versions) != ((1, 0) if options.list else (2, 1)):
        parser.error("needs --version TEXT FOLDER IMAGE, or --list IMAGE")

    try:
        if options.list:
            list_image(options.paths[0])
            return
        folder, path = options.paths
        version = options.version or read_version(options.version_from)
        image = make_image(read_folder(os.fsencode(folder)), version)
        if options.max_size is not None and len(image) > options.max_size:
            raise Refused(f"{folder}: its image would have {len(image)} bytes, "
                          f"and at most {options.max_size} fit")
        write_if_changed(path, image)
        if options.header:
            write_if_changed(options.header, make_header(image))
    except (Refused, OSError) as error:
        sys.exit(f"make-rom.py: {error}")


if __name__ == "__main__":
    main()
