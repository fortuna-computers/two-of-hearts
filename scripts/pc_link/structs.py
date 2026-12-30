"""The structs of kernel/introspection.h, of kernel/pc-link/requests.h and signatures.h, and the
first fields of a Connection. When this file is loaded they are compared with the C ones, field by field."""
import ctypes
from ctypes import c_char, c_int, c_int64, c_uint, c_uint32
from types import SimpleNamespace

from .library import FIELDS


class IntrospectionRequest(ctypes.Structure):
    _fields_ = [("part", c_char * 32), ("name", c_char * 32), ("number", c_uint32),
                ("item", c_uint32), ("texts_count", c_uint32), ("texts", (c_char * 64) * 8)]


class IntrospectionField(ctypes.Structure):
    _fields_ = [("min", c_int64), ("max", c_int64), ("name", c_char * 32), ("help", c_char * 128),
                ("wanted", c_char * 256), ("type", c_uint32), ("reserved", c_uint32)]


class IntrospectionPart(ctypes.Structure):
    _fields_ = [("name", c_char * 32), ("cause", c_char * 32), ("state", c_char * 64),
                ("error", c_char * 64), ("last_error", c_char * 64),
                ("last_error_time", c_char * 64), ("is_driver", c_uint32), ("failed", c_uint32),
                ("errors", c_uint32), ("restarts", c_uint32)]


class IntrospectionValue(ctypes.Structure):
    _fields_ = [("field", IntrospectionField), ("text", c_char * 64),
                ("normal_limits", c_char * 64), ("can_change", c_uint32), ("normal", c_uint32)]


class IntrospectionItemField(ctypes.Structure):
    _fields_ = [("name", c_char * 32), ("text", c_char * 64)]


class IntrospectionItem(ctypes.Structure):
    _fields_ = [("count", c_uint32), ("more", c_uint32), ("fields", IntrospectionItemField * 16)]


class IntrospectionAction(ctypes.Structure):
    _fields_ = [("name", c_char * 32), ("help", c_char * 128), ("arguments_count", c_uint32),
                ("reserved", c_uint32), ("arguments", IntrospectionField * 8)]


class IntrospectionText(ctypes.Structure):
    _fields_ = [("text", c_char * 256)]


class RequestStart(ctypes.Structure):
    _fields_ = [("number", c_uint32), ("call", c_uint32)]


class IntrospectStart(ctypes.Structure):
    _fields_ = [("version", c_uint32), ("operation", c_uint32)]


class AnswerStart(ctypes.Structure):
    _fields_ = [("number", c_uint32), ("error", c_uint32)]


class Signature(ctypes.Structure):
    """What a call for resources takes and gives, a letter for each."""
    _fields_ = [("call", c_uint32), ("name", c_char * 20), ("arguments", c_char * 9),
                ("results", c_char * 9)]


class Connection(ctypes.Structure):
    """Only its beginning: C allocates it."""
    _fields_ = [("state", c_int), ("end", c_int), ("other_version", c_uint32), ("id", c_uint32),
                ("resent", c_uint), ("missed", c_uint)]


STRUCTS = {struct.__name__: struct for struct in (
    IntrospectionRequest, IntrospectionField, IntrospectionPart, IntrospectionValue,
    IntrospectionItemField, IntrospectionItem, IntrospectionAction, IntrospectionText,
    RequestStart, IntrospectStart, AnswerStart, Signature, Connection)}


def find_difference(fields):
    """Compares the structs above with rows (struct, field, offset, size), all that C has. Returns
    the first difference in words, or None."""
    left = {(name, field[0]) for name, struct in STRUCTS.items() for field in struct._fields_}
    for name, field, offset, size in fields:
        struct = STRUCTS.get(name)
        if not struct:
            return f"{name} is only in C"
        if field is None:
            if ctypes.sizeof(struct) != size:
                return f"{name} has {size} bytes in C and {ctypes.sizeof(struct)} in Python"
            continue
        here = getattr(struct, field, None)
        if here is None:
            return f"{name}.{field} is only in C"
        if (here.offset, here.size) != (offset, size):
            return (f"{name}.{field} is at {offset} with {size} bytes in C, "
                    f"and at {here.offset} with {here.size} in Python")
        left.discard((name, field))
    if left:
        return f"{'.'.join(min(left))} is only in Python"
    return None


def to_python(value):
    """A struct as a plain object with the same names: texts as str, structs and lists inside it
    too, the lists only with what is in use."""
    if isinstance(value, bytes):
        return value.decode("utf-8", "replace")
    if isinstance(value, ctypes.Array):
        return [to_python(one) for one in value]
    if not isinstance(value, ctypes.Structure):
        return value
    plain = SimpleNamespace(**{name: to_python(getattr(value, name))
                               for name, _ in value._fields_ if name != "reserved"})
    if isinstance(value, IntrospectionItem):
        plain.fields = plain.fields[:plain.count]
    if isinstance(value, IntrospectionAction):
        plain.arguments = plain.arguments[:plain.arguments_count]
    return plain


_difference = find_difference(FIELDS)
if _difference:
    raise ImportError(f"scripts/pc_link/structs.py doesn't match the C headers: {_difference}")
