# minimp3

The MP3 decoder, by lieff. Only `library/soundfiles/mp3.c` uses it, which defines `MINIMP3_IMPLEMENTATION`.

- Version: commit `eeac2cfdd459f29581132419f870c55cb76c1ddc` of https://github.com/lieff/minimp3 (master, 2026-12-13),
  taken from Ace of Clubs' `sdk/mp3/`.
- License: `LICENSE`, CC0.

`minimp3.h` is the author's: don't edit it. It is the only file taken: `minimp3_ex.h`, the player, the tests and the
vectors are left out. To update it, copy it again from a newer commit and run the tests of `soundfiles`, also the
board's `soundfiles-speed`.

Built with `MINIMP3_ONLY_MP3` (only layer III) and `MINIMP3_NO_SIMD` (the P4 has none that it knows); the output is
16-bit PCM.
