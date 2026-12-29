#!/usr/bin/env python3
"""Makes kernel/audio/instruments.c: MIDI's 128 instruments and its drums, from the files of
third_party/freedoom-genmidi.

Usage: scripts/instruments.py          writes the table
       scripts/instruments.py --names  prints the names, with their numbers

Only for a change of the instruments: the table is committed, and the build doesn't call this.
"""
import argparse
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = os.path.join(ROOT, "third_party", "freedoom-genmidi")
TABLE = os.path.join(ROOT, "kernel", "audio", "instruments.c")

DRUM_FIRST = 35
DRUM_LAST = 81
MISSING_DRUM = 69  # the cabasa: kernel/audio/our-instruments.c

# Doom's player counts the octaves one lower than MIDI: its note 57 is 440 Hz. Without this all the
# instruments are an octave too low. test/kernel/audio-midi.c measures them.
OCTAVE = 12

DOUBLE, FIXED = 1, 2  # INSTRUMENT_... of synth.h
TUNE_NONE = 128

# The two waves of each pair of a Half, in its order.
PAIRS = [
    ("m_am_vibrato_eg", "c_am_vibrato_eg"),
    ("m_ksl_volume", "c_ksl_volume"),
    ("m_attack_decay", "c_attack_decay"),
    ("m_sustain_release", "c_sustain_release"),
    ("m_waveform", "c_waveform"),
]

HEAD = """\
/* MIDI's instruments and drums. Made by scripts/instruments.py, which says how: don't edit it.
 * From Freedoom, by ConSiGno and others; the license is third_party/freedoom-genmidi/COPYING.md. */
#include "instruments.h"

"""


def read_config():
    """The lists of instruments and of drums, as Freedoom's modules read them."""
    sys.dont_write_bytecode = True
    sys.path.insert(0, SOURCE)
    before = os.getcwd()
    os.chdir(SOURCE)  # they look for instruments/ there
    try:
        import config
    finally:
        os.chdir(before)
    drums = DRUM_LAST - DRUM_FIRST + 1
    if len(config.INSTRUMENTS) != 128 or len(config.PERCUSSION) != drums:
        sys.exit("instruments.py: config.py hasn't 128 instruments and %d drums" % drums)
    return config.INSTRUMENTS, config.PERCUSSION


def name_of(instrument):
    # "(DMX)", "(DMX FIXED)", "(New)" and "* " only tell the versions of the set apart.
    return re.sub(r"\s*\((DMX.*|new)\)|^\* ", "", instrument.voice1["name"], flags=re.I).strip()


def half_text(voice, offset):
    if voice is None:
        return "{ .offset = 0 }"
    for wave in ("m_waveform", "c_waveform"):
        if voice[wave] > 7:
            sys.exit("instruments.py: %s has the unknown wave %d" % (voice["name"], voice[wave]))
    pairs = ", ".join("{ 0x%02x, 0x%02x }" % (voice[a], voice[b]) for a, b in PAIRS)
    # The upper 4 bits are the sides, left and right.
    return "{ %s, 0x%02x, %d }" % (pairs, voice["feedback_fm"] & 0x0F, offset + OCTAVE)


def instrument_text(instrument, number):
    double = instrument.voice2 is not None
    fixed = instrument.fixed_note is not None
    kind = (DOUBLE if double else 0) | (FIXED if fixed else 0)
    note = instrument.fixed_note if fixed else 0
    return (
        "    { /* %d %s */\n" % (number, name_of(instrument))
        + "        %d, %d, %d,\n" % (kind, note, TUNE_NONE + instrument.tune)
        + "        { %s,\n" % half_text(instrument.voice1, instrument.offset1)
        + "          %s },\n" % half_text(instrument.voice2, instrument.offset2)
        + "    },\n"
    )


def table_text(instruments, drums):
    text = HEAD + "const Instrument midi_instruments[128] = {\n"
    for number, instrument in enumerate(instruments):
        text += instrument_text(instrument, number)
    text += "};\n\nconst Instrument midi_drums[DRUM_LAST - DRUM_FIRST + 1] = {\n"
    for key, drum in enumerate(drums, DRUM_FIRST):
        if key == MISSING_DRUM:
            text += "    { .kind = 0 }, /* %d: our_cabasa */\n" % key
        else:
            text += instrument_text(drum, key)
    return text + "};\n"


def main():
    parser = argparse.ArgumentParser(usage=__doc__)
    parser.add_argument("--names", action="store_true")
    instruments, drums = read_config()
    if parser.parse_args().names:
        for first, some in ((0, instruments), (DRUM_FIRST, drums)):
            for number, instrument in enumerate(some, first):
                missing = instrument.voice1["name"] == "Null Instrument"
                print(number, "Cabasa (ours)" if missing else name_of(instrument))
        return
    with open(TABLE, "w") as file:
        file.write(table_text(instruments, drums))


if __name__ == "__main__":
    main()
