#!/usr/bin/env python3
"""Writes the header that test/programs/soundfiles-xm-math.c compares with: numbers of the range that libxm uses, and
what Python calculates with them, as the bits of a float.

Usage: soundfiles-xm-math.py > soundfiles-xm-math.h"""
import math
import struct


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def as_float(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def table(name, function, numbers):
    print(f"static const uint32_t {name}[][2] = {{")
    for number in map(as_float, numbers):
        print(f"    {{ 0x{bits(number):08x}, 0x{bits(function(number)):08x} }}, /* {number:g} */")
    print("};")


print("#include <stdint.h>")
# The periods of linear frequencies, the notes of Amiga's, and arpeggios.
table("powers", lambda x: 2**x,
      [(4608 - period) / 768 for period in range(0, 65536, 331)] + [note / -192 for note in range(-2048, 2048, 37)]
      + [note / -12 for note in range(16)] + [-126, 126, 0.99999994, -0.00001])
# Frequencies of a sound, by that of a middle C.
table("logarithms", math.log2,
      [frequency / 8363 for frequency in (1, 2, 1000, 4181, 8000, 8362, 8363, 8364, 11025, 11827, 16726, 44100, 48000,
                                          2**31, 2**32 - 256)] + [1 + n / 100 for n in range(100)])
# Each place between left and right.
table("roots", math.sqrt, [n / 256 for n in range(257)] + [2])
