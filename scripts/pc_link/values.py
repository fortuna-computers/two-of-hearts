"""The arguments and results of the calls for resources, as the lists of values that go over the link.
The letters of each call come from kernel/pc-link/signatures.c. What they mean: doc/internals/pc-link.md,
"Calls for resources"."""
import operator
import struct

from .library import read_table
from .structs import Signature

# By name: the number of the call, the letters of its arguments, and those of its results.
CALLS = {row.name.decode(): (row.call, row.arguments.decode(), row.results.decode())
         for row in read_table(Signature, "signatures")}

_NUMBER, _DECIMAL, _SIZE = struct.Struct("<q"), struct.Struct("<d"), struct.Struct("<I")


# ---- Writing ----

def _write_number(value):
    number = operator.index(value)
    if not -2**63 <= number < 2**63:
        raise ValueError(f"a number must fit in 64 bits: {number}")
    return _NUMBER.pack(number)


def _write_text(value):
    if not isinstance(value, str):
        raise TypeError(f"a text must be a str, not {value!r}")
    data = value.encode()
    if b"\0" in data:
        raise ValueError(f"a text can't have a zero: {value!r}")
    return _SIZE.pack(len(data)) + data


def _write_data(value):
    data = bytes(memoryview(value))  # bytes(5) would be five zeros
    return _SIZE.pack(len(data)) + data


def _write_list(write, values):
    if isinstance(values, (str, bytes)):
        raise TypeError(f"not a list: {values!r}")
    values = list(values)
    return _SIZE.pack(len(values)) + b"".join(map(write, values))


_WRITERS = {
    "n": _write_number,
    "d": _DECIMAL.pack,
    "t": _write_text,
    "b": _write_data,
    "N": lambda values: _write_list(_write_number, values),
    "T": lambda values: _write_list(_write_text, values),
}


def write_values(letters, values):
    """The bytes of the values, one for each letter. ValueError or TypeError: one can't be written."""
    if len(letters) != len(values):
        raise TypeError(f"{len(letters)} arguments are needed, not {len(values)}")
    return b"".join(_WRITERS[letter](value) for letter, value in zip(letters, values))


# ---- Reading ----

class _Reader:
    def __init__(self, data):
        self.data, self.position = data, 0

    def take(self, size):
        piece = self.data[self.position:self.position + size]
        if len(piece) < size:
            raise ValueError("the values end too early")
        self.position += size
        return piece

    def number(self):
        return _NUMBER.unpack(self.take(8))[0]

    def decimal(self):
        return _DECIMAL.unpack(self.take(8))[0]

    def size(self):
        return _SIZE.unpack(self.take(4))[0]

    def bytes(self):
        return self.take(self.size())

    def text(self):
        return self.bytes().decode("utf-8", "replace")

    def numbers(self):
        return [self.number() for _ in range(self.size())]

    def texts(self):
        return [self.text() for _ in range(self.size())]


_READERS = {"n": _Reader.number, "d": _Reader.decimal, "t": _Reader.text, "b": _Reader.bytes,
            "N": _Reader.numbers, "T": _Reader.texts}


def read_values(letters, data):
    """The values, as a tuple. ValueError: the bytes aren't those of these letters."""
    reader = _Reader(data)
    values = tuple(_READERS[letter](reader) for letter in letters)
    if reader.position != len(data):
        raise ValueError(f"{len(data) - reader.position} bytes after the values")
    return values
