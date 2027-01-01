"""What the screen of a computer shows, as a picture. Description: doc/internals/pc-tool.md, "Screenshots"."""
import ctypes
import struct
import zlib
from dataclasses import dataclass

from .library import library
from .link import LinkError, Refused
from .resources import WithResources

TRIES = 3  # a size that changes in the middle begins again
CELL_BYTES = 4  # a TextCell of devices/graphics.h
COLOR_BYTES = 2
PALETTE_BYTES = 256 * COLOR_BYTES


def _text_colors():
    """Those of the text mode, from the library."""
    colors = (ctypes.c_uint8 * 3 * 16).in_dll(library, "text_colors")
    return [tuple(color) for color in colors]


def _chunk(name, data):
    return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))


@dataclass(frozen=True)
class Picture:
    """pixels: width * height bytes, line after line, each the number of a color. colors: (red, green, blue),
    each from 0 to 255."""
    width: int
    height: int
    pixels: bytes
    colors: list

    def save(self, path):
        """As a PNG with a palette."""
        lines = b"".join(b"\0" + self.pixels[y * self.width:(y + 1) * self.width]  # 0: no filter
                         for y in range(self.height))
        data = (b"\x89PNG\r\n\x1a\n"
                + _chunk(b"IHDR", struct.pack(">IIBBBBB", self.width, self.height, 8, 3, 0, 0, 0))
                + _chunk(b"PLTE", bytes(one for color in self.colors for one in color))
                + _chunk(b"IDAT", zlib.compress(lines))
                + _chunk(b"IEND", b""))
        with open(path, "wb") as file:
            file.write(data)


class _SizeChanged(Exception):
    pass


class WithScreen(WithResources):
    """The part of Computer for its screen."""

    def screenshot(self):
        """A Picture of what the screen shows, in the text mode too."""
        for left in reversed(range(TRIES)):
            try:
                return self._take_picture()
            except _SizeChanged:
                if not left:
                    raise LinkError("the size of the screen kept changing") from None
            except Refused as error:
                if error.name != "ERROR_GONE" or not left:
                    raise

    def _take_picture(self):
        with self.open_database("/dev/screen/settings") as settings:
            width, height = settings["width"], settings["height"]
            if not width:
                raise LinkError("no screen has come yet")
            text_mode = settings["text_mode"]
            if text_mode:
                columns, rows = settings["text_columns"], settings["text_rows"]
                cursor = (settings["text_cursor_column"], settings["text_cursor_row"],
                          settings["text_cursor_visible"])
        if text_mode:
            return self._draw_text(width, height, columns, rows, cursor)
        return self._read_picture(width, height)

    def _draw_text(self, width, height, columns, rows, cursor):
        """The computer has no picture of its text: the PC draws it, with the kernel's own code."""
        with self.open_block("/dev/screen/text") as block:
            cells = block.read()
        pixels = ctypes.create_string_buffer(width * height)
        if len(cells) != columns * rows * CELL_BYTES or not library.library_text_picture(
                cells, columns, rows, width, height, *cursor, pixels):
            raise _SizeChanged
        return Picture(width, height, pixels.raw, _text_colors())

    def _read_picture(self, width, height):
        try:
            block = self.open_block("/dev/screen/screenshot")
        except Refused as error:
            if error.name != "ERROR_FILE_NOT_FOUND":
                raise
            raise LinkError("this mode has no picture that can be read") from None
        with block:
            data = block.read()
        if len(data) != width * height + PALETTE_BYTES:
            raise _SizeChanged
        # 0x0RGB, the low byte first, and 17 times each makes 0 to 255.
        colors = [((color >> 8 & 15) * 17, (color >> 4 & 15) * 17, (color & 15) * 17)
                  for color, in struct.iter_unpack("<H", data[width * height:])]
        return Picture(width, height, data[:width * height], colors)
