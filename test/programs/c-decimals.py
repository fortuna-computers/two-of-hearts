#!/usr/bin/env python3
"""Writes the header that test/programs/c-decimals.c compares with: texts, and what the PC's strtod and strtof, which
round each number once, make of them.

Usage: c-decimals.py > c-decimals.h"""
import ctypes
import json
import math
import random
import struct
from decimal import Decimal, getcontext
from fractions import Fraction

libc = ctypes.CDLL(None, use_errno=True)
libc.strtod.restype = ctypes.c_double
libc.strtof.restype = ctypes.c_float
getcontext().prec = 1200
ERANGE = 34


def convert(function, text):
    """The number, how many characters it took, and whether it was too large or too small."""
    encoded = ctypes.create_string_buffer(text.encode())
    end = ctypes.c_void_p()
    ctypes.set_errno(0)
    value = function(encoded, ctypes.byref(end))
    return value, end.value - ctypes.addressof(encoded), ctypes.get_errno() == ERANGE


def number(bits):
    return struct.unpack("<d", struct.pack("<Q", bits))[0]


def exact(value):
    """A Fraction whose divisor is a power of 2, with all its digits."""
    return str(Decimal(value.numerator) / Decimal(value.denominator))


def between(value, next_value):
    """The middle of two neighbours, and a bit below and above it: a second rounding would go wrong there."""
    middle = (Fraction(value) + Fraction(next_value)) / 2
    for change in (0, 1, -1):
        yield exact(middle * (1 + change * Fraction(1, 2**70)))


def texts():
    yield from ("0", "-0", "+1", "1.", ".5", "007", "  12 ", "\\t\\n-3.5e2x".encode().decode("unicode_escape"), "1e5", "1E+05",
                "1e-5", "1.5abc", "1e", "1e+", "2e-x", "1.2.3", "9999999999", "123456789012345678", "1,5")
    yield from ("", ".", "-", "+.", "e5", "abc", "-.e1", " ", "i", "in", "na")
    yield from ("inf", "-INF", "infinity", "Infinit", "infx", "nan", "NaN(abc_1)x", "nan(ab-", "nan(", "-nan")
    yield from ("0x", "0x.", "0xg", "0x1", "0x1p", "0x1p+", "0x1.8p1", "-0X.8P-1", "0x1.fffffffffffff8p0",
                "0x1.fffffffffffff7p0", "0x1.00000000000008p0", "0x1.000000000000080000001p0", "0x1p-1074", "0x1p-1075",
                "0x1.8p-1075", "0x1p-1076", "0x1p1023", "0x1p1024", "0x1.000001p0", "0x1.0000010000001p0",
                "0x0000.00001p20", "0x123456789abcdef01", "0x1.fffffep127", "0x1.ffffffp127", "0x1p-149", "0x1p-150", "0x1.00000003p-1044",
                "0x1.8p-149", "0x1.000002p-127", "0x1p99999999999", "0x1p-99999999999")
    yield from ("1e308", "1.7976931348623157e308", "1.7976931348623158e308", "1.7976931348623159e308", "1e309", "-1e999",
                "4.9e-324", "2.4703282292062327e-324", "2.4703282292062328e-324", "1e-400", "1e-999",
                "2.2250738585072011e-308", "2.2250738585072014e-308", "1e99999999999999999999", "1e-99999999999999999999",
                "0e99999999999", "3.4028234e38", "3.4028235677973366e38", "3.4028235677973367e38", "1e39", "1e-45",
                "7.006492321624085e-46", "7.006492321624086e-46", "1e-46", "1.17549435e-38", "1.1754943e-38")
    yield from ("9007199254740993", "9007199254740992.999999999999999999999", "9007199254740993.000000000000000000001", "1e22",
                "1e23", "8.5e22", "6.02214076e23", "0.1", "0.30000000000000004", "0." + "0" * 400 + "1e400",
                "1" + "0" * 400 + "e-400", "0." + "3" * 1000, "9" * 1000, "9" * 300 + "." + "9" * 700,
                "1." + "0" * 998 + "1")
    yield from between(1.0, 1 + 2.0**-52)
    yield from between(2.0**-1022, 2.0**-1022 + 2.0**-1074)
    yield from between(5e-324, 1e-323)
    for _ in range(60):
        value = abs(number(random.getrandbits(64)))
        if math.isfinite(value):
            yield f"{value:.16e}"
            yield f"{value:.{random.randint(0, 30)}e}"
    for _ in range(40):  # with 13 to 20 digits, and with fewer bits near the smallest
        digits = f"{random.getrandbits(80):020x}"[:random.randint(13, 20)]
        yield f"0x{digits[0]}.{digits[1:]}p{random.choice((random.randint(-1078, -1018), random.randint(-154, -120), 0))}"
    for _ in range(12):  # of float: with a double in between, those near the middle would round twice
        value = random.randint(2**23, 2**24 - 1) * 2.0 ** random.randint(-60, 60)
        yield from between(value, value + math.ulp(value) * 2**29)
    for _ in range(12):
        value = random.randint(1, 2**22) * 2.0**-149
        yield from between(value, value + 2.0**-149)


random.seed(8232)
print("static const Case cases[] = {")
for text in texts():
    double, took, double_range = convert(libc.strtod, text)
    single, single_took, single_range = convert(libc.strtof, text)
    assert took == single_took
    double_bits = struct.unpack("<Q", struct.pack("<d", double))[0]
    single_bits = struct.unpack("<I", struct.pack("<f", single))[0]
    print(f"    {{ {json.dumps(text)}, {took}, {double_bits:#x}, {single_bits:#x}, {int(double_range)}, {int(single_range)} }},")
print("};")
