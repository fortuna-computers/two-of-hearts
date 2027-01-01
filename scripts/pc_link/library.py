"""Loads the packet code, which is the kernel's own C code (library.c, connection.h,
signatures.h)."""
import ctypes
import os
import pathlib
from ctypes import (POINTER, c_bool, c_char_p, c_int, c_int64, c_size_t, c_uint, c_uint32,
                    c_uint64, c_void_p)

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent

# Gets the text that arrives outside the packets: context, where it is, its size.
TextFunction = ctypes.CFUNCTYPE(None, c_void_p, c_void_p, c_size_t)


class Number(ctypes.Structure):
    """A row of library_numbers."""
    _fields_ = [("name", c_char_p), ("value", c_int64)]


class Field(ctypes.Structure):
    """A row of library_fields."""
    _fields_ = [("struct", c_char_p), ("field", c_char_p), ("offset", c_uint32),
                ("size", c_uint32)]


FUNCTIONS = {
    "library_connection_new": (c_void_p, [c_int, TextFunction]),
    "library_connection_free": (None, [c_void_p]),
    "library_error_name": (c_char_p, [c_int]),
    "library_text_picture": (c_bool, [c_char_p, c_uint, c_uint, c_uint, c_uint, c_uint, c_uint,
                                      c_bool, c_char_p]),
    "error_text": (c_char_p, [c_int]),
    "connection_open": (None, [c_void_p, c_uint32, c_uint64]),
    "connection_close": (None, [c_void_p]),
    "connection_received": (None, [c_void_p, c_char_p, c_size_t, c_uint64]),
    "connection_next": (c_size_t, [c_void_p, POINTER(c_void_p), c_uint64]),
    "connection_wait_ms": (c_uint32, [c_void_p, c_uint64]),
    "connection_send": (c_bool, [c_void_p, c_char_p, c_size_t]),
    "connection_message": (c_bool, [c_void_p, POINTER(c_void_p), POINTER(c_size_t)]),
    "connection_taken": (None, [c_void_p]),
    "connection_pause": (None, [c_void_p]),
    "connection_resume": (None, [c_void_p, c_uint64]),
}


def _load():
    path = pathlib.Path(os.environ.get("PC_LINK_LIBRARY") or ROOT / "build/pc/libpc-link.so")
    if not path.exists():
        raise ImportError(f"{path} doesn't exist: run make first")
    loaded = ctypes.CDLL(str(path.resolve()))
    for name, (result, arguments) in FUNCTIONS.items():
        function = getattr(loaded, name)
        function.restype = result
        function.argtypes = arguments
    return loaded


def read_table(row, name):
    """The rows of a table in the library, up to the one of zeros."""
    rows = ctypes.cast(ctypes.addressof(ctypes.c_char.in_dll(library, name)), POINTER(row))
    count = 0
    while getattr(rows[count], row._fields_[0][0]):
        count += 1
    return rows[:count]


library = _load()

# The numbers of the C headers, by name, such as NUMBERS["INTROSPECTION_VERSION"].
NUMBERS = {row.name.decode(): row.value for row in read_table(Number, "library_numbers")}

# (struct, field, offset, size); field is None for the size of the whole struct.
FIELDS = [(row.struct.decode(), row.field.decode() if row.field else None, row.offset, row.size)
          for row in read_table(Field, "library_fields")]
