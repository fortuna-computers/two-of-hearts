# Freedoom's instruments

MIDI's 128 instruments and its drums, as numbers for the AdLib sound card. `scripts/instruments.py` makes
`kernel/audio/instruments.c` from them; nothing here is compiled.

- From https://github.com/freedoom/freedoom, `lumps/genmidi`. The instruments are commit
  `8c0a4bc4c5e441daa2548d7b3ff85057bd63ba37` (2023-06-24).
- By ConSiGno and Sneakernets: they are those of [DMXOPL](https://github.com/sneakernets/DMXOPL), given to
  Freedoom with ConSiGno's permission. Five are not, since they were the same as Doom's own: instrument 107
  (shamisen) and the drums 36, 76 and 77 are Freedoom's older ones, and drum 69 (cabasa) is missing.
- License: `COPYING.md` (BSD, 3 clauses).

`config.py` lists the instruments, with their files, octaves and tuning. The files of `instruments/` have the
numbers, and the other modules read them. All are as in Freedoom: don't edit them. What we change is done by
the script: the octave, and the sides (left and right), which are taken away.
