#!/usr/bin/env python3
"""Writes the header that test/programs/c-printf.c compares with: formats, values, and what the PC's snprintf makes of them.

Usage: c-printf.py > c-printf.h"""
import ctypes
import itertools
import json
import math
import random

libc = ctypes.CDLL(None)


def integer(value, kind="int"):
    """An argument, for ctypes and for C."""
    kinds = {
        "int": (ctypes.c_int, f"{value}"),
        "unsigned": (ctypes.c_uint, f"{value}u"),
        "long": (ctypes.c_long, f"{value}L"),
        "unsigned long": (ctypes.c_ulong, f"{value}UL"),
        "long long": (ctypes.c_longlong, f"{value}LL" if value != -(2**63) else "(-9223372036854775807LL - 1)"),
        "unsigned long long": (ctypes.c_ulonglong, f"{value}ULL"),
        "size_t": (ctypes.c_size_t, f"(size_t){value}"),
        "intmax_t": (ctypes.c_longlong, f"(intmax_t){value}"),
        "ptrdiff_t": (ctypes.c_ssize_t, f"(ptrdiff_t){value}"),
    }
    ctype, text = kinds[kind]
    return ctype(value), text


def decimal(value):
    if math.isnan(value):
        return ctypes.c_double(value), "(double)NAN"
    if math.isinf(value):
        return ctypes.c_double(value), "(double)INFINITY" if value > 0 else "-(double)INFINITY"
    return ctypes.c_double(value), value.hex()


def string(value):
    return ctypes.c_char_p(value.encode()), json.dumps(value)


def whole_numbers():
    for flags in ("", "-", "+", " ", "0", "+0", "-+"):
        for value, size in ((42, "6"), (-42, "6"), (0, "6.3"), (-7, "1")):
            yield f"[%{flags}{size}d]", integer(value)
    for format, value in itertools.product(("%x", "%#X", "%#o", "%#10x", "%-#10xe", "%#010x", "%u", "%.5u"), (0, 48879)):
        yield format, integer(value, "unsigned")
    for value in (-(2**31), 2**31 - 1):
        yield "%d", integer(value) if value > 0 else (ctypes.c_int(value), "(-2147483647 - 1)")
    yield "%i|%.0d|%.0d", integer(5), integer(0), integer(1)
    yield "%ld %lu %lx", integer(-2000000000, "long"), integer(4000000000, "unsigned long"), integer(255, "unsigned long")
    for value in (-(2**63), 2**63 - 1, 10**18, -1):
        yield "%lld", integer(value, "long long")
    yield "%llu %#llx %llo", *(integer(2**64 - 1, "unsigned long long"),) * 3
    yield "%zu %jd %td", integer(4000000000, "size_t"), integer(-(2**40), "intmax_t"), integer(-5, "ptrdiff_t")
    yield "%hd %hhd %hu %hhu", *(integer(70000 + 200),) * 4
    yield "%*d|%-*d|%*d|%.*d|%.*d", integer(5), integer(1), integer(5), integer(2), integer(-5), integer(3), integer(4), \
        integer(4), integer(-4), integer(5)
    yield "%2$d %1$s %2$05d", string("first"), integer(2)
    yield "%3$*1$.*2$f", integer(9), integer(2), decimal(2.345)


def texts():
    for format in ("%s", "%10s|", "%-10s|", "%.3s", "%10.3s", "%.0s", "%.10s"):
        yield format, string("words")
    yield "%.*s|%*s", integer(2), string("words"), integer(-4), string("x")
    yield "%c%5c|%-5c|", *(integer(ord(letter)) for letter in "abc")
    yield "100%% of %s%%%d", string("it"), integer(1)
    yield "", integer(0)
    yield "%s and %d and %s", string("é中"), integer(3), string("")


def decimals():
    special = (0.0, -0.0, math.inf, -math.inf, math.nan, 1.0, 1e10)
    for format, value in itertools.product(("%f", "%+8.2e|", "%-9g|", "%09.1f", "% G"), special):
        yield format, decimal(value)
    for value in (0.5, 1.5, 2.5, -0.5, 999.5, 0.05, 1e15 + 0.5):
        yield "%.0f %.0e %.0g %.1f", *(decimal(value),) * 4
    for value in (0.1, 1 / 3, 2 / 3, 5e-324, 2.2250738585072014e-308, 2.2250738585072009e-308, 1.7976931348623157e308,
                  9007199254740993.0, 123456789012345678.0, 1e22, 1e23, 8.41e21, 9.5367431640625e-07, 4.35, 0.000035,
                  2.0**-1000, 2.0**1000, 1e-5, 9.995, 1.005, 0.3):
        yield "%.17g %g", *(decimal(value),) * 2
        yield "%.3f", decimal(value)
        yield "%.25e", decimal(value)
    for value in (0.1, 1e-7, 123.456, 1e-90):
        yield "%.100f", decimal(value)
    yield "%.1100f", decimal(5e-324)
    yield "%.800e", decimal(2.2250738585072009e-308)
    for value in (100000.0, 1000000.0, 999999.5, 0.0001, 0.00001234, 1.5):
        yield "%g %#.3g %.10g %G", *(decimal(value),) * 4
    yield "%#.0f %#.0e %#x", decimal(3.0), decimal(3.0), integer(1)
    for value in (0.0, 1.0, -0.1, 3.999, 1.9999999999999998, 1.7976931348623157e308, 2.2250738585072014e-308, math.inf):
        yield "%a %A", *(decimal(value),) * 2
    for digits in range(0, 15):
        yield f"%.{digits}a", decimal(1 / 3)
    yield "%.0a %.0a %.1a", decimal(1.5), decimal(1.25), decimal(-1.09375)
    yield "%20.3a|%-20.3a|%020a|%+a|%#.0a", *(decimal(0.7),) * 5
    for _ in range(40):
        value = random.choice((1, -1)) * random.uniform(1, 10) * 10.0 ** random.randint(-300, 300)
        digits = random.randint(0, 20)
        yield f"%.{digits}e %.{digits}g", *(decimal(value),) * 2
    for _ in range(20):
        value = random.uniform(-1, 1) * 10.0 ** random.randint(0, 20)
        yield f"%.{random.randint(0, 20)}f", decimal(value)


random.seed(8232)
text = ctypes.create_string_buffer(2000)
for number, (format, *arguments) in enumerate((*whole_numbers(), *texts(), *decimals()), 1):
    length = libc.snprintf(text, ctypes.c_size_t(len(text)), format.encode(), *(value for value, _ in arguments))
    assert 0 <= length < len(text), format
    wanted = json.dumps(text.value.decode(), ensure_ascii=False)
    print(f"CASE({number}, {wanted}, {json.dumps(format)}, {', '.join(c for _, c in arguments)})")
