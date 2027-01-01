#!/usr/bin/env python3
"""Writes the header that test/programs/c-arithmetic.c compares with: numbers, and what Python calculates with them.

Usage: c-arithmetic.py > c-arithmetic.h
Decimals are written as their bits. Python's are those of the PC's processor, which follows IEEE 754; what its
division refuses is calculated here."""
import math
import random
import struct
from fractions import Fraction

NAN = 0x7FF8000000000000
LEAST, MOST = -(2**63), 2**63 - 1


def number(bits):
    return struct.unpack("<d", struct.pack("<Q", bits))[0]


def bits(value):
    return NAN if math.isnan(value) else struct.unpack("<Q", struct.pack("<d", value))[0]


def divide(a, b):
    if b != 0:
        return a / b
    if a == 0 or math.isnan(a) or math.isnan(b):
        return math.nan
    return math.copysign(math.inf, a) * math.copysign(1, b)


def float_bits(value):
    """The nearest float to an exact Fraction, the even one in a tie. Never through a double: it would round twice."""
    sign, value = (0x80000000, -value) if value < 0 else (0, value)
    if value == 0:
        return sign
    exponent = -126
    while value >= Fraction(2) ** (exponent + 1):
        exponent += 1
    steps = round(value / Fraction(2) ** (exponent - 23))  # Python's round goes to the even one
    # A float without the hidden 1 has exponent 0, and one more step at the top moves to the next exponent.
    result = steps + ((exponent + 126) << 23)
    return sign | min(result, 0x7F800000)


def double_to_float(value):
    if math.isnan(value):
        return 0x7FC00000
    if math.isinf(value) or value == 0:
        return (0x80000000 if math.copysign(1, value) < 0 else 0) | (0x7F800000 if value else 0)
    return float_bits(Fraction(value))


def signed(value):
    value &= 2**64 - 1
    return value - 2**64 if value > MOST else value


def c_signed(value):
    return f"{value}LL" if value != LEAST else "(-9223372036854775807LL - 1)"


def table(kind, name, rows):
    print(f"static const {kind} {name}[] = {{")
    for row in rows:
        print("    { " + ", ".join(row) + " },")
    print("};\n")


def decimal_pairs():
    special = [0.0, -0.0, 1.0, -1.5, 3.0, 0.1, math.inf, -math.inf, math.nan, 5e-324, 2.2250738585072009e-308,
               2.2250738585072014e-308, 1.7976931348623157e308, 9007199254740993.0]
    pairs = [(a, b) for a in special for b in special]
    for _ in range(60):  # any exponents
        pairs.append((number(random.getrandbits(64)), number(random.getrandbits(64))))
    for _ in range(60):  # near each other, where adding and subtracting round and cancel
        a = random.uniform(-100, 100)
        pairs.append((a, random.choice([1, -1]) * a * random.uniform(0.5, 2)))
    for _ in range(20):  # results that are too small for a normal number
        pairs.append((random.uniform(1, 2) * 2.0**-520, random.uniform(1, 2) * 2.0 ** random.randint(-540, -500)))
    return pairs


def whole_pairs():
    special = [0, 1, -1, 7, -10, 2**31, -(2**31), 2**32, 2**32 - 1, 10**18, MOST, LEAST]
    pairs = [(a, b) for a in special for b in special]
    for size in range(1, 65, 2):  # dividing by each size
        for _ in range(5):
            pairs.append((signed(random.getrandbits(64)), signed(random.getrandbits(size) | 1 << (size - 1))))
    return pairs


def hexadecimal(value, width=16):
    return f"0x{value:0{width}x}" + ("ULL" if width == 16 else "U")


def main():
    random.seed(1)
    print("/* Made by test/programs/c-arithmetic.py. */")
    rows = []
    for a, b in decimal_pairs():
        order = 3 if math.isnan(a) or math.isnan(b) else (a > b) - (a < b)
        rows.append([hexadecimal(bits(x)) for x in (a, b, a + b, a - b, a * b, divide(a, b))] + [str(order)])
    table("DecimalPair", "decimal_pairs", rows)

    rows = []
    for a, b in whole_pairs():
        ua, ub = a % 2**64, b % 2**64
        quotient = rest = uquotient = urest = 0
        if b != 0:
            uquotient, urest = divmod(ua, ub)
            quotient = signed(abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1))
            rest = a - b * (abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1))
        rows.append([c_signed(x) for x in (a, b, signed(a * b), quotient, rest)] +
                    [hexadecimal(x) for x in (uquotient, urest)])
    table("WholePair", "whole_pairs", rows)

    wholes = sorted({x for pair in whole_pairs() for x in pair} |
                    {2**53 + 1, 2**53 + 3, -(2**53) - 1, 2**24 + 1, 2**24 + 3, 2**60 + 2**36, 2**60 + 2**36 + 1, MOST - 511})
    rows = []
    for x in wholes:
        u = x % 2**64
        rows.append([c_signed(x), hexadecimal(bits(float(x))), hexadecimal(bits(float(u))),
                     hexadecimal(float_bits(Fraction(x)), 8), hexadecimal(float_bits(Fraction(u)), 8),
                     hexadecimal(bits(float(signed(x << 32) >> 32))), hexadecimal(bits(float(u % 2**32)))])
    table("FromWhole", "from_wholes", rows)

    decimals = [0.0, -0.0, 0.5, 0.999, -0.999, 1.5, -2.5, 16777217.0, 2147483647.0, -2147483648.0, 4294967295.0,
                2.0**52 + 0.5, 2.0**53 - 1, -(2.0**62) * 1.9, 2.0**63 - 1024, -(2.0**63), 2.0**64 - 2048, 1e-310,
                math.inf, -math.inf, math.nan, 1e39, -1e39, 1e-46, 1.1754943508222875e-38, 1.1754943e-38, 1e-40,
                3.4028235677973366e38, 3.4028235677973362e38, 1 + 2.0**-24, 1 + 3 * 2.0**-24, 1 + 2.0**-24 + 2.0**-50]
    decimals += [random.uniform(-1, 1) * 2.0 ** random.randint(-150, 130) for _ in range(40)]
    decimals += [random.uniform(-1, 1) * 2.0 ** random.randint(0, 63) for _ in range(40)]
    rows = []
    for x in decimals:
        finite = math.isfinite(x)
        whole = math.trunc(x) if finite else 0
        fits = [finite and low <= whole <= high
                for low, high in ((-(2**31), 2**31 - 1), (0, 2**32 - 1), (LEAST, MOST), (0, 2**64 - 1))]
        rows.append([hexadecimal(bits(x)), hexadecimal(double_to_float(x), 8), hexadecimal(whole % 2**64),
                     str(sum(1 << i for i, fit in enumerate(fits) if fit))])
    table("FromDecimal", "from_decimals", rows)


if __name__ == "__main__":
    main()
