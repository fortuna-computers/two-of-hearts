#!/usr/bin/env python3
"""Writes the header that test/programs/c-rare-math.c compares with: numbers, and what each function gives for them.

Usage: c-rare-math.py > c-rare-math.h
For long double Python has nothing: the calculations with 128 bits come from exact fractions, as the bits of the result,
and the functions from series with 120 digits, written with more bits than any long double has. The functions of complex
numbers are Python's cmath."""
import cmath
import decimal
import math
import random
from decimal import Decimal
from fractions import Fraction

decimal.getcontext().prec = 120
ENOUGH = Decimal(10) ** -115  # a term that adds nothing any more

# ---- Numbers of 128 bits: 1 of sign, 15 of exponent, 112 of fraction ----
SIGN, INFINITE, NAN = 1 << 127, 0x7FFF << 112, 0x7FFF8 << 108


def value(bits):
    """Of a number that isn't infinite."""
    exponent, digits = bits >> 112 & 0x7FFF, bits & (1 << 112) - 1
    if exponent > 0:
        digits |= 1 << 112
    size = Fraction(digits) * Fraction(2) ** (max(exponent, 1) - 16383 - 112)
    return -size if bits & SIGN else size


def nearest(number):
    """The bits of the number nearest to a Fraction, the even one in a tie."""
    sign, number = (SIGN, -number) if number < 0 else (0, number)
    if number == 0:
        return sign
    exponent = max(number.numerator.bit_length() - number.denominator.bit_length() - 1, -16382)
    if number >= Fraction(2) ** (exponent + 1):
        exponent += 1
    steps = round(number / Fraction(2) ** (exponent - 112))  # Python's round goes to the even one
    # One without the hidden 1 has exponent 0, and one more step at the top moves to the next exponent.
    return sign | min(steps + (exponent + 16382 << 112), INFINITE)


def is_nan(bits):
    return bits & ~SIGN > INFINITE


def is_infinite(bits):
    return bits & ~SIGN == INFINITE


def divide(a, b):
    sign, sizes = (a ^ b) & SIGN, (a & ~SIGN, b & ~SIGN)
    if is_nan(a) or is_nan(b) or sizes in ((0, 0), (INFINITE, INFINITE)):
        return NAN
    if is_infinite(a) or sizes[1] == 0:
        return sign | INFINITE
    if is_infinite(b) or sizes[0] == 0:
        return sign
    return sign | nearest(value(sizes[0]) / value(sizes[1]))


def multiply(a, b):
    sign, sizes = (a ^ b) & SIGN, (a & ~SIGN, b & ~SIGN)
    if is_nan(a) or is_nan(b) or sizes in ((0, INFINITE), (INFINITE, 0)):
        return NAN
    if is_infinite(a) or is_infinite(b):
        return sign | INFINITE
    return sign | nearest(value(sizes[0]) * value(sizes[1]))


def add(a, b):
    if is_nan(a) or is_nan(b) or (is_infinite(a) and is_infinite(b) and a != b):
        return NAN
    if is_infinite(a) or is_infinite(b):
        return a if is_infinite(a) else b
    if value(a) + value(b) == 0:
        return a & b & SIGN  # only -0 and -0 give -0
    return nearest(value(a) + value(b))


def compare(a, b):
    """-1, 0 or 1, and 2 if one is no number."""
    if is_nan(a) or is_nan(b):
        return 2
    # Infinity has the bits of 2 to the 16384, more than any other.
    return (value(a) > value(b)) - (value(a) < value(b))


def pairs():
    """500 to divide."""
    one, least, normal, most = 16383 << 112, 1, 1 << 112, INFINITE - 1
    special = [0, SIGN, one, SIGN | one, least, SIGN | least, normal - 1, normal, most, SIGN | most, INFINITE, SIGN | INFINITE, NAN]
    found = [(a, b) for a in special for b in special]

    def any_number(low, high):
        """With an exponent from low to high, and sometimes few digits, so that results are exact or ties."""
        digits = random.getrandbits(112)
        if random.random() < 0.3:
            digits = digits >> 90 << random.choice((0, 50, 90))
        return random.getrandbits(1) << 127 | random.randint(low, high) << 112 | digits

    for _ in range(40):  # just above and below 1, and a divisor of all ones
        found.append((one + random.randint(0, 9), one + random.randint(0, 9)))
        found.append((any_number(16000, 16800), one + normal - 1))
    for _ in range(40):  # too small for all the digits, with ties, or too large
        found.append((any_number(1, 60), any_number(16383, 16450)))
        found.append((random.getrandbits(random.randint(1, 112)), 16383 + random.randint(1, 5) << 112))
        found.append((any_number(32700, 32766), any_number(16300, 16390)))
        found.append((any_number(0, 2), random.getrandbits(random.randint(1, 112))))
    while len(found) < 500:
        found.append((any_number(16200, 16600), any_number(16200, 16600)))
    return found


# ---- The functions, with 120 digits ----
def arctangent(x):
    halvings = 0
    while abs(x) > Decimal("0.05"):
        x = x / (1 + (1 + x * x).sqrt())
        halvings += 1
    total, power, n = Decimal(0), x, 1
    while abs(power) > ENOUGH * abs(x):
        total += power / n
        power *= -x * x
        n += 2
    return total * 2**halvings


PI = 4 * arctangent(Decimal(1))


def sine(x):
    with decimal.localcontext() as context:
        context.prec = 160
        x = x % (2 * PI) if abs(x) > 7 else x
        total, term, n = Decimal(0), x, 1
        while abs(term) > ENOUGH * abs(x):
            total += term
            term *= -x * x / ((n + 1) * (n + 2))
            n += 2
    return +total


def cosine(x):
    half = sine(x / 2)
    return 1 - 2 * half * half


def arcsine(x):
    return PI / 2 * x if abs(x) == 1 else arctangent(x / (1 - x * x).sqrt())


def error_function(x):
    total, term, n = Decimal(0), x, 0
    while abs(term) > ENOUGH:
        total += term / (2 * n + 1)
        n += 1
        term *= -x * x / n
    return 2 * total / PI.sqrt()


def bernoulli(count):
    """The first ones, B(0), B(1), ..."""
    found = []
    for m in range(count):
        found.append(Fraction(int(m == 0)) - sum(math.comb(m, k) * b / (m - k + 1) for k, b in enumerate(found)))
    return found


BERNOULLI = bernoulli(81)


def log_gamma(x):
    """Of the size of gamma, by Stirling's series, which is exact enough for large numbers."""
    below = Decimal(1)
    while x < 100:
        below *= x
        x += 1
    total = (x - Decimal("0.5")) * x.ln() - x + (2 * PI).ln() / 2
    for n in range(1, 41):
        b = BERNOULLI[2 * n]
        total += Decimal(b.numerator) / b.denominator / (2 * n * (2 * n - 1) * x ** (2 * n - 1))
    return total - abs(below).ln()


def gamma(x):
    return log_gamma(x).exp() * (-1 if x < 0 and math.floor(x) % 2 else 1)


def half_exponentials(sign):
    return lambda x: (x.exp() + sign * (-x).exp()) / 2


TWO = Decimal(2)
WIDE, NARROW = "LIKE_LONG_DOUBLE", "LIKE_DOUBLE_ON_128_BITS"
ONE_ARGUMENT = (
    ("sqrtl", WIDE, Decimal.sqrt, (2, 3, 0.1, 1e300, 7e-310)),
    ("cbrtl", WIDE, lambda x: ((abs(x).ln() / 3).exp()).copy_sign(x), (2, -3, 0.1, 1e300, 7e-310)),
    ("sinl", WIDE, sine, (0.5, -3, 100.25, 1e22, 1e-10)),
    ("cosl", WIDE, cosine, (0.5, -3, 100.25, 1e22, 1.5707963267948966)),
    ("tanl", WIDE, lambda x: sine(x) / cosine(x), (0.5, -3, 100.25, 1e22, 1e-10)),
    ("asinl", WIDE, arcsine, (0.25, -0.75, 1, 0.999, 1e-10)),
    ("acosl", WIDE, lambda x: PI / 2 - arcsine(x), (0.25, -0.75, -1, 0.999, 1e-10)),
    ("atanl", WIDE, arctangent, (0.25, -0.75, 2, 1e10, 1e-10)),
    ("exp2l", WIDE, lambda x: (x * TWO.ln()).exp(), (0.5, -3.7, 1000.25, -12000.3, 1e-10)),
    ("exp10l", WIDE, lambda x: (x * Decimal(10).ln()).exp(), (0.5, -3.7, 10.25, -12.3, 3)),
    ("expl", NARROW, Decimal.exp, (0.5, -3.7, 100.25, -600.3, 1e-10)),
    ("expm1l", NARROW, lambda x: x.exp() - 1, (0.5, -3.7, 100.25, -60.3, 1e-10)),
    ("logl", NARROW, Decimal.ln, (0.5, 3.7, 1.0001, 1e300, 1e-300)),
    ("log2l", NARROW, lambda x: x.ln() / TWO.ln(), (0.3, 3.7, 1.0001, 1e300, 1e-300)),
    ("log10l", NARROW, Decimal.log10, (0.5, 3.7, 1.0001, 1e300, 1e-300)),
    ("log1pl", NARROW, lambda x: (1 + x).ln(), (0.5, 3.7, -0.9, 1e300, 1e-10)),
    ("sinhl", NARROW, half_exponentials(-1), (0.5, -3.7, 100.25, -600.3, 1e-10)),
    ("coshl", NARROW, half_exponentials(1), (0.5, -3.7, 100.25, -600.3, 1e-10)),
    ("tanhl", NARROW, lambda x: half_exponentials(-1)(x) / half_exponentials(1)(x), (0.5, -3.7, 10.25, -0.3, 1e-10)),
    ("asinhl", NARROW, lambda x: (x + (x * x + 1).sqrt()).ln(), (0.5, -3.7, 100.25, 1e100, 1e-10)),
    ("acoshl", NARROW, lambda x: (x + (x * x - 1).sqrt()).ln(), (1.5, 3.7, 100.25, 1e100, 1.0001)),
    ("atanhl", NARROW, lambda x: ((1 + x) / (1 - x)).ln() / 2, (0.5, -0.9, 0.25, 0.999, 1e-10)),
    ("erfl", NARROW, error_function, (0.5, -1, 2.25, 4.5, 1e-10)),
    ("erfcl", NARROW, lambda x: 1 - error_function(x), (0.5, -1, 2.25, 4.5, 6)),
    ("tgammal", NARROW, gamma, (0.5, 5, 10.1, -1.5, 100.5)),
    ("lgammal", NARROW, log_gamma, (0.5, 3.7, 100, 1e10, -0.5)),
)
TWO_ARGUMENTS = (
    ("atan2l", WIDE, lambda y, x: arctangent(y / x) + (PI.copy_sign(y) if x < 0 else 0),
     ((1, 3), (-1, 3), (1, -3), (-0.1, -7), (1e-5, 1e5))),
    ("hypotl", WIDE, lambda a, b: (a * a + b * b).sqrt(), ((1, 3), (-0.1, 7), (1e300, 1e299), (1e-300, 2e-300), (1e10, 1e-10))),
    ("powl", NARROW, lambda a, b: (a.ln() * b).exp(), ((2, 0.5), (1.5, 100), (0.1, 30.5), (10, -3), (1.0001, 12345.5))),
)
COMPLEX = ("exp", "log", "sqrt", "sin", "cos", "tan", "sinh", "cosh", "tanh", "asin", "acos", "atan", "asinh", "acosh", "atanh")
PLACES = (0.5 + 0.25j, -0.75 + 1.5j, 2 - 1j, -1.25 - 0.5j, 0.125 + 3j)


def as_long_double(number):
    """A Decimal as C's hexadecimal, with 160 bits."""
    number = Fraction(number)
    if number == 0:
        return "0.0L"
    size = abs(number)
    shift = 160 - (size.numerator.bit_length() - size.denominator.bit_length())
    return f"{'-' if number < 0 else ''}0x{round(size * Fraction(2) ** shift):x}p{-shift}L"


def words(bits):
    return "{ { " + ", ".join(f"0x{bits >> 32 * i & 0xFFFFFFFF:08x}" for i in range(4)) + " } }"


def table(kind, name, rows):
    print(f"static const {kind} {name}[] = {{")
    for row in rows:
        print("    { " + ", ".join(row) + " },")
    print("};\n")


random.seed(826)
print("/* Made by test/programs/c-rare-math.py. */")
numbers = pairs()
table("Division", "divisions", [[words(x) for x in (a, b, divide(a, b))] for a, b in numbers])
table("Calculation", "calculations",
      [[words(x) for x in (a, b, add(a, b), add(a, b ^ SIGN), multiply(a, b))] + [str(compare(a, b))]
       for a, b in random.sample(numbers[:169], 20) + random.sample(numbers[169:], 30)])
table("Row", "rows", [[f'"{name}"', f"{name}, NULL", precision, as_long_double(x), "0", as_long_double(function(Decimal(x)))]
                      for name, precision, function, places in ONE_ARGUMENT for x in places] +
      [[f'"{name}"', f"NULL, {name}", precision, as_long_double(a), as_long_double(b),
        as_long_double(function(Decimal(a), Decimal(b)))]
       for name, precision, function, places in TWO_ARGUMENTS for a, b in places])


def complex_row(name, functions, z, w, want):
    return [f'"{name}"', functions] + [repr(part) for number in (z, w, want) for part in (number.real, number.imag)]


table("ComplexRow", "complex_rows",
      [complex_row(f"c{name}", f"c{name}, c{name}f, c{name}l, NULL, NULL, NULL", z, 0j, getattr(cmath, name)(z))
       for name in COMPLEX for z in PLACES] +
      [complex_row("cpow", "NULL, NULL, NULL, cpow, cpowf, cpowl", z, w, z**w)
       for z, w in zip(PLACES, (2 + 0j, 0.5 - 1j, -1.5 + 0.25j, 3 + 1j, 0.25 + 0.25j))])
