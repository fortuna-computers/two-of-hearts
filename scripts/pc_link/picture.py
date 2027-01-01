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
RED = 255  # its number in the picture of the differences, after the grays


def _text_colors():
    """Those of the text mode, from the library."""
    colors = (ctypes.c_uint8 * 3 * 16).in_dll(library, "text_colors")
    return [tuple(color) for color in colors]


def _unreadable(path):
    return ValueError(f"{path}: not a PNG that can be read here; save it with pc-link.py screenshot")


def _chunks(data):
    """The data of each chunk of a PNG, by name; those of IDAT in one."""
    chunks, place = {}, 8
    while place < len(data):
        size, name = struct.unpack_from(">I4s", data, place)
        chunks[name] = chunks.get(name, b"") + data[place + 8:place + 8 + size]
        place += 12 + size
    return chunks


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

    @classmethod
    def load(cls, path):
        """Reads a PNG of the kind that save writes, and no other."""
        with open(path, "rb") as file:
            data = file.read()
        if data[:8] != b"\x89PNG\r\n\x1a\n":
            raise _unreadable(path)
        try:
            chunks = _chunks(data)
            width, height, *kind = struct.unpack(">IIBBBBB", chunks[b"IHDR"])
            lines = zlib.decompress(chunks[b"IDAT"])
            colors = list(struct.iter_unpack("BBB", chunks[b"PLTE"]))
        except (KeyError, struct.error, zlib.error):
            raise _unreadable(path) from None
        # 8 bits, with a palette; each line begins with its filter, and 0 is none.
        if kind != [8, 3, 0, 0, 0] or len(lines) != (width + 1) * height or any(lines[::width + 1]):
            raise _unreadable(path)
        pixels = b"".join(lines[y * (width + 1) + 1:(y + 1) * (width + 1)] for y in range(height))
        return cls(width, height, pixels, colors)

    @classmethod
    def from_block(cls, width, height, data):
        """Of what /dev/screen/screenshot has: the pixels, and then the palette."""
        # 0x0RGB, the low byte first, and 17 times each makes 0 to 255.
        colors = [((color >> 8 & 15) * 17, (color >> 4 & 15) * 17, (color & 15) * 17)
                  for color, in struct.iter_unpack("<H", data[width * height:])]
        return cls(width, height, data[:width * height], colors)

    def seen(self):
        """The color of each pixel as it is seen, 2 bytes, 0x0RGB, the low one first: what two pictures that look
        the same have the same, whatever the numbers of their colors. The checksum of check-picture.c is of these."""
        if any(part % 17 for color in self.colors for part in color):
            raise ValueError("a color that the screen can't show: it has 4 bits for each part")
        if self.pixels and max(self.pixels) >= len(self.colors):
            raise ValueError("a pixel with a color that the palette doesn't have")
        low, high = bytearray(256), bytearray(256)
        for number, (red, green, blue) in enumerate(self.colors):
            low[number] = green // 17 << 4 | blue // 17
            high[number] = red // 17
        seen = bytearray(2 * len(self.pixels))
        seen[0::2] = self.pixels.translate(low)
        seen[1::2] = self.pixels.translate(high)
        return bytes(seen)

    def wrong_pixels(self, expected):
        """The places, line after line, where it doesn't look as `expected`, which has the same size."""
        ours, theirs = self.seen(), expected.seen()
        if ours == theirs:
            return []
        pairs = zip(memoryview(ours).cast("H"), memoryview(theirs).cast("H"))
        return [place for place, (one, other) in enumerate(pairs) if one != other]

    def difference(self, wrong):
        """This picture in grays, with the pixels of these places in red."""
        grays = bytearray(256)
        for number, (red, green, blue) in enumerate(self.colors):
            grays[number] = min((red * 30 + green * 59 + blue * 11) // 100, RED - 1)
        pixels = bytearray(self.pixels.translate(grays))
        for place in wrong:
            pixels[place] = RED
        return Picture(self.width, self.height, bytes(pixels), [(gray,) * 3 for gray in range(RED)] + [(255, 0, 0)])


class _SizeChanged(Exception):
    pass


class WithScreen(WithResources):
    """The part of Computer for its screen."""

    pictures_folder = None  # of check_picture, in a user test: where it leaves the pictures of a failure
    has_check_program = False  # of check_picture: its program is already in /tmp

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
        return Picture.from_block(width, height, data)
