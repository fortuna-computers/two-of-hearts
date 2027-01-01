#!/usr/bin/env python3
"""Writes the header that test/programs/c-time.c compares with: times in several zones, and what the PC's C library makes
of them.

Usage: c-time.py > c-time.h"""
import ctypes
import json
import os

libc = ctypes.CDLL(None)
FIELDS = ("sec", "min", "hour", "mday", "mon", "year", "wday", "yday", "isdst")


class Tm(ctypes.Structure):
    _fields_ = [(name, ctypes.c_int) for name in FIELDS] + [("gmtoff", ctypes.c_long), ("zone", ctypes.c_char_p)]


libc.mktime.restype = ctypes.c_int64
DAY = 86400
# Each letter of strftime, and the ways to fill the numbers.
LETTERS = "aAbBcCdDeFgGhHIjmMnprRSstTuUVwWxXyYzZ%"
FORMAT = "|".join(f"%{letter}" for letter in LETTERS) + "|%-d|%_H|%0e|%Ey|%Od"

ZONES = ("UTC0", "BRT3", "<-03>3", "<+0545>-5:45", "EST5EDT,M3.2.0,M11.1.0", "EST5EDT", "CET-1CEST,M3.5.0,M10.5.0/3",
         "AEST-10AEDT,M10.1.0,M4.1.0/3", "<-02>2<-01>,M3.5.0/-1,M10.5.0/0", "XXX3YYY1:30,J60/2,J300/1", "AAA-1BBB,59,299/4")
TIMES = [
    0, -1, 1, -DAY, -2208988800,            # 1970, and 1900-01-01
    951782399, 951782400, 951868800,        # 29 February 2000
    -2203891200, 4107542400, 1709164800,    # the 28th or 1 March of 1900 and 2100, and 29 February 2024
    2**31 - 1, 2**31, 2**32, -(2**31) - 1,  # 2038, 2106 and 1901
    253402300799 - DAY, 32503680000,        # the end of 9999, and 3000
    1798761599, 1798761600, 1230768000, 1262304000, 1104537600, 1609459200,  # turns of the year, for the weeks
]
TURNS = [1772953200, 1793512800,  # the turns of summer time of 2026: the United States
         1774746000, 1792890000,  # Europe
         1775318400, 1791043200]  # Australia


def fields(tm):
    return ", ".join(str(getattr(tm, name)) for name in FIELDS)


def set_zone(zone):
    os.environ["TZ"] = zone
    libc.tzset()


def text_of(tm):
    buffer = ctypes.create_string_buffer(1000)
    assert libc.strftime(buffer, ctypes.c_size_t(1000), FORMAT.encode(), ctypes.byref(tm)) > 0
    return buffer.value.decode()


def conversions():
    for zone in ZONES:
        set_zone(zone)
        turns = [turn + offset for turn in TURNS for offset in (-3601, -1, 0, 3600)]
        summers = [1783000000, 1767000000]
        for time in (TIMES if zone in ("UTC0", "<-03>3", "AEST-10AEDT,M10.1.0,M4.1.0/3") else [0, 1709164800]) + turns + summers:
            tm = Tm()
            libc.localtime_r(ctypes.byref(ctypes.c_int64(time)), ctypes.byref(tm))
            yield f'    {{ "{zone}", {time}, {{ {fields(tm)} }}, {tm.gmtoff}, {json.dumps(text_of(tm))} }},'


def wrong_fields():
    """What mktime makes right: too much, too little, and both."""
    cases = [(0, 0, 0, 32, 0, 126), (0, 0, 0, 0, 2, 124), (0, 0, 0, 0, 2, 126), (60, 59, 23, 31, 11, 125), (-1, 0, 0, 1, 0, 70),
             (0, 0, 0, 1, 12, 126), (0, 0, 0, 1, -1, 126), (0, 0, 0, 1, -13, 126), (0, 0, 25, 28, 1, 124),
             (100000, -100, 5, 366, 30, 100), (0, 0, 0, -400, 5, 126), (0, 0, 0, 29, 1, 200), (2000000000, 0, 0, 1, 0, 70),
             (0, -2000000, 0, 1, 0, 138), (0, 0, 12, 1, 6, 126)]
    for zone in ("UTC0", "<-03>3", "CET-1CEST,M3.5.0,M10.5.0/3"):
        set_zone(zone)
        for case in cases:
            if "," in zone and max(map(abs, case)) > 100000:
                continue  # C doesn't say whether summer time is that of the date before or after so many seconds
            tm = Tm(*case, 0, 0, -1)
            time = libc.mktime(ctypes.byref(tm))
            yield f'    {{ "{zone}", {{ {", ".join(map(str, case))}, 0, 0, -1 }}, {time}, {{ {fields(tm)} }} }},'


print(f"#define FORMAT {json.dumps(FORMAT)}")
print("static const Conversion conversions[] = {", *conversions(), "};", sep="\n")
print("static const Repair repairs[] = {", *wrong_fields(), "};", sep="\n")
