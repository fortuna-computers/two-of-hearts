#!/usr/bin/env python3
"""Writes the header that test/programs/c-math.c compares with: numbers, and what each function of math.h gives for them.

Usage: c-math.py > c-math.h
The results are Python's, which for most functions asks the PC's C library, and exact fractions for fma. lgamma is the
PC's: Python has its own, which near 1 and 2 is wrong in the last digits. Bessel's functions, which Python lacks, are
calculated here with 60 digits. All are written as their bits."""
import ctypes
import decimal
import math
import random
import struct
from decimal import Decimal
from fractions import Fraction

libm = ctypes.CDLL("libm.so.6")
decimal.getcontext().prec = 60
PI = Decimal("3.14159265358979323846264338327950288419716939937510582097494")
EULER = Decimal("0.577215664901532860606512090082402431042159335939923598805767")
INF, NAN = math.inf, math.nan
LEAST, NORMAL, MOST = 5e-324, 2.0**-1022, 1.7976931348623157e308
LEAST_FLOAT, NORMAL_FLOAT, MOST_FLOAT = 2.0**-149, 2.0**-126, 3.4028234663852886e38


def bits(value):
    return 0x7FF8000000000000 if math.isnan(value) else struct.unpack("<Q", struct.pack("<d", value))[0]


def float_bits(value):
    """Of the float nearest to a double."""
    if math.isnan(value):
        return 0x7FC00000
    try:
        return struct.unpack("<I", struct.pack("<f", value))[0]
    except OverflowError:
        return 0xFF800000 if value < 0 else 0x7F800000


def as_float(value):
    return struct.unpack("<f", struct.pack("<I", float_bits(value)))[0]


def exact_float_bits(value):
    """Of the float nearest to a Fraction that isn't 0, the even one in a tie. Never through a double: it would round twice."""
    exponent = -126
    while abs(value) >= Fraction(2) ** (exponent + 1):
        exponent += 1
    return float_bits(round(value / Fraction(2) ** (exponent - 23)) * 2.0 ** (exponent - 23))


def of_the_pc(name, *numbers):
    function = getattr(libm, name)
    function.restype = ctypes.c_double
    return function(*map(ctypes.c_double, numbers))


def calculate(name, *numbers):
    """Python's, and where it refuses the numbers, as in log(0), what the PC's C library gives."""
    try:
        return OWN[name](*numbers) if name in OWN else getattr(math, PYTHON.get(name, name))(*numbers)
    except (ValueError, OverflowError, ZeroDivisionError):
        return of_the_pc(name, *numbers)


def whole(function):
    """floor and the like: the sign of a 0 and what isn't finite stay."""
    return lambda x: math.copysign(function(x), x) if math.isfinite(x) else x


def half_away(x):
    down = math.floor(abs(x))
    return down + (abs(x) - down >= 0.5)


def first_kind(order, x):
    """Bessel's J, by its series."""
    half = Decimal(x) / 2
    term = half**order / math.factorial(order)
    total, k = term, 0
    while abs(term) > Decimal(10) ** -50 or k < abs(half):
        k += 1
        term *= -half * half / (k * (k + order))
        total += term
    return total


def second_kind(order, x):
    """Bessel's Y: 0 by its series, 1 by what ties it to J, and the others from the two before them."""
    half = Decimal(x) / 2
    term, sums, total, k = Decimal(1), Decimal(0), Decimal(0), 0
    while abs(term) > Decimal(10) ** -50 or k < abs(half):
        k += 1
        term *= -half * half / (k * k)
        sums += Decimal(1) / k
        total -= term * sums
    before = 2 / PI * ((half.ln() + EULER) * first_kind(0, x) + total)
    if order == 0:
        return before
    now = (first_kind(1, x) * before - 2 / (PI * Decimal(x))) / first_kind(0, x)
    for n in range(1, order):
        before, now = now, 2 * n / Decimal(x) * now - before
    return now


PYTHON = {"tgamma": "gamma"}  # where its name is another
OWN = {
    "floor": whole(math.floor), "ceil": whole(math.ceil), "trunc": whole(math.trunc), "round": whole(half_away),
    "rint": whole(round), "nearbyint": whole(round),
    "exp10": lambda x: float(Decimal(10) ** Decimal(x)) if abs(x) < 400 else 10.0**x,
    "lgamma": lambda x: of_the_pc("lgamma", x),
    "j0": lambda x: float(first_kind(0, x)), "j1": lambda x: float(first_kind(1, x)),
    "y0": lambda x: float(second_kind(0, x)), "y1": lambda x: float(second_kind(1, x)),
}


def spread(low, high, count):
    """From low to high, each about as many times larger than the one before."""
    return [low * (high / low) ** (i / (count - 1)) * random.uniform(0.9, 1.1) for i in range(count)]


def signs(numbers):
    return [sign * number for number in numbers for sign in (1, -1)]


def one_argument():
    special = [0.0, -0.0, LEAST, -LEAST, NORMAL, MOST, -MOST, INF, -INF, NAN]
    special_float = [LEAST_FLOAT, -LEAST_FLOAT, NORMAL_FLOAT, MOST_FLOAT, -MOST_FLOAT]
    common = special + special_float
    turns = signs([n * math.pi / 2 for n in (1, 2, 3, 4, 5, 51, 10000)])
    angles = turns + signs(spread(1e-9, 1e6, 12)) + [1e22, 1e300, 2.0**120, 0.7853981633974483, 6381956970095103 * 2.0**797]
    unit = [1.0, -1.0, 1.5, -2.0, 0.5, -0.5, 1 - 2.0**-53, 2.0**-25 - 1] + signs(spread(1e-9, 0.999, 10))
    powers = signs(spread(1e-9, 80, 10)) + [1.0, -1.0, 88.7, 89.0, -87.5, -104.0, 709.7, 709.8, -708.5, -745.1, -746.0, 1023.5,
                                            1024.0, -1074.0, -1076.0, 127.5, 128.0, -149.0, 308.2, 308.3, 38.5]
    positive = [1.0, 1 + 2.0**-52, 1 - 2.0**-53, 1 + 2.0**-23, 2.0, 10.0, 1000.0, math.e, -1.0] + spread(0.5, 2, 8) + spread(1e-30, 1e30, 14)
    halves = signs([0.5, 1.5, 2.5, 0.49999999999999994, 1 - 2.0**-53, 1.0, 7.3, 8388607.5, 8388608.0, 4503599627370495.5,
                    4503599627370496.0, 2251799813685247.75, 9007199254740991.0, 123456.789, 0.49999997])
    gammas = [1.0, 2.0, 3.0, 5.0, 23.0, 24.0, 0.5, 1.5, -0.5, -1.5, -1.0, -2.0, -170.5, 170.6, 171.5, 172.0, 35.0, 35.1, 1e-5,
              -1e-5, 1e-300] + spread(0.01, 100, 14) + [-x for x in spread(0.3, 40, 6)]
    bessels = [0.001, 0.25, 0.5, 1.0, 1.9, 2.0, 3.0, 4.4, 4.6, 5.0, 6.5, 8.0, 9.5, 11.0, 13.0, 16.5, 20.0, 33.0, 50.0, 75.0]
    for names, tolerances, numbers in (
            ("sqrt", (0, 0), common + positive + spread(1e-300, 1e300, 15)),
            ("floor ceil trunc round rint nearbyint", (0, 0), common + halves),
            ("fabs", (0, 0), common + [1.5, -1.5]),
            ("exp exp2 expm1 exp10", (2, 1), common + powers),
            ("log log2 log10 log1p", (2, 1), common + positive + [-0.5, -0.999, 1e-10, -1e-10]),
            ("cbrt", (2, 1), common + positive + [-8.0, 27.0]),
            ("sin cos tan", (2, 1), common + angles),
            ("asin acos atanh", (2, 1), common + unit),
            ("atan asinh tanh", (2, 1), common + unit + signs(spread(1, 1e20, 8))),
            ("sinh cosh", (2, 1), common + powers),
            ("acosh", (2, 1), common + positive),
            ("tgamma lgamma", (4, 4), common + gammas),
            ("erf erfc", (4, 4), common + unit + signs([0.84375, 1.25, 2.857, 5.9, 6.1, 26.0, 28.0, 3.9, 10.0])),
            ("j0 j1", (4, 4), bessels + [-x for x in bessels[:6]]),
            ("y0 y1", (4, 4), bessels)):
        for name in names.split():
            yield name, tolerances, numbers


def two_arguments():
    special = [0.0, -0.0, 1.0, -1.0, 0.5, -2.0, 3.0, INF, -INF, NAN, LEAST, MOST]
    pairs = [(a, b) for a in special for b in special]
    near = [(random.uniform(-50, 50), random.uniform(-20, 20)) for _ in range(25)]
    powers = [(random.uniform(0, 50), random.uniform(-20, 20)) for _ in range(25)] + [(1 + 2.0**-30, 1e9), (0.999, 1e5),
              (2.0, 1023.5), (2.0, -1074.0), (2.0, -1075.5), (10.0, 308.0), (10.0, -5.0), (-3.0, 35.0), (-3.0, 34.0)]
    far = [(1e300, 3.0), (1e22, 7.0), (5.0, 2.0), (7.0, 2.0), (-5.0, 2.0), (1e-310, 3e-320), (1e30, 1.1)]
    yield "pow", (2, 1), pairs + powers
    yield "atan2", (2, 1), pairs + near
    yield "hypot", (2, 1), pairs + near + [(3.0, 4.0), (1e200, 1e200), (1e-200, 1e-200), (3e-310, 4e-310)]
    yield "fmod", (0, 0), pairs + near + far
    yield "remainder", (0, 0), pairs + near + far
    yield "nextafter", (0, None), pairs + near


def hexadecimal(value, width):
    return f"0x{value:0{width}x}" + ("ULL" if width == 16 else "U")


def table(kind, name, rows, width):
    print(f"static const {kind} {name}[] = {{")
    for row in rows:
        print("    { " + ", ".join(hexadecimal(value, width) for value in row) + " },")
    print("};")


def functions(kind, tests):
    entries = []
    for name, (tolerance, float_tolerance), numbers in tests:
        numbers = [number if isinstance(number, tuple) else (number,) for number in numbers]
        table(f"{kind}Row", f"{name}_rows", [[bits(x) for x in (*row, calculate(name, *row))] for row in numbers], 16)
        floats = [tuple(map(as_float, row)) for row in numbers] if float_tolerance is not None else []
        # A double that became 0 or infinity as a float would be there many times, and a pole isn't a number any more.
        floats = list({tuple(map(float_bits, row)): row for row in floats}.values())
        if kind == "One" and name[0] in "jy":
            floats = [row for row in floats if row[0] > 0]
        if floats:
            table(f"{kind}FloatRow", f"{name}_float_rows",
                  [[float_bits(x) for x in (*row, calculate(name, *row))] for row in floats], 8)
        entries.append(f'    {{ "{name}", {name}, {f"{name}f" if floats else "NULL"}, {tolerance}, {float_tolerance or 0}, '
                       f'{name}_rows, {f"{name}_float_rows" if floats else "NULL"}, {len(numbers)}, {len(floats)} }},')
    print(f"static const {kind} {kind.lower()}_argument[] = {{\n" + "\n".join(entries) + "\n};\n")


def multiply_and_add():
    """Where rounding twice would go wrong, and any other numbers."""
    for size, error in ((52, 2.0**-52), (23, 2.0**-23)):
        one = 1 + error
        yield from ((one, one, -1 - 2 * error), (one, one, 0.5), (one, 1 - error, -1.0), (one, 1 + error, 2.0**-(size * 2 + 10)),
                    (1 + 2.0**-(size // 2 + 1), 1 + 2.0**-(size // 2 + 1), 2.0**-(size * 2 + 5)))
    yield from ((1e300, 1e10, -1e308), (2.0**-600, 2.0**-450, 2.0**-1074), (1e-160, 1e-160, 1e-322), (3.0, 4.0, 5.0))
    yield from ((2.0**-70, 2.0**-70, 2.0**-126), (2.0**-80, 3 * 2.0**-70, 2.0**-149))
    for _ in range(40):
        a, b = (random.uniform(1, 2) * 2.0 ** random.randint(-30, 30) for _ in range(2))
        yield a, b, -a * b * random.choice((1, 1 + 2.0**-20, 0.5, 2.0**-54, 2.0**-25))


random.seed(825)
print("/* Made by test/programs/c-math.py. */")
functions("One", one_argument())
functions("Two", two_arguments())
rows, float_rows = [], []
for numbers in multiply_and_add():
    a, b, c = map(Fraction, numbers)
    if a * b + c != 0:
        try:
            result = float(a * b + c)
        except OverflowError:
            result = INF
        rows.append([bits(x) for x in (*numbers, result)])
    floats = tuple(map(as_float, numbers))
    if all(map(math.isfinite, floats)):
        a, b, c = map(Fraction, floats)
        if a * b + c != 0:
            float_rows.append([float_bits(x) for x in floats] + [exact_float_bits(a * b + c)])
table("ThreeRow", "fma_rows", rows, 16)
table("ThreeFloatRow", "fma_float_rows", float_rows, 8)
