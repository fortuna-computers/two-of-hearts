# libxm

The FastTracker 2 replayer, by Romain "Artefact2" Dalmaso. Only `library/soundfiles/` uses it: `libxm-xm.c`,
`libxm-load.c` and `libxm-play.c` include one of its files each.

- Version: commit `f39f47cbd5738e996483a1dcb2283ac6f7038b7c` of https://github.com/Artefact2/libxm (master, 2026-11-19),
  taken from Ace of Clubs' `sdk/xm/`.
- License: `LICENSE`, WTFPL 2.

The files in `src/` are the author's: don't edit them. `xm.h` is the author's `src/xm.h.in` with its one substitution
made by hand: `@XM_SAMPLE_TYPE@` is `int16_t`. `analyze.c`, the examples and the build files are left out.

The options that its CMake would give are in `library/soundfiles/xm-config.h`, with the three functions of `<math.h>`
that it calls. `library/soundfiles/xm-compat/` has the two headers of C23 that musl lacks.

To update it, copy the four files and `xm.h.in` again from a newer commit, and run the tests of `soundfiles`, also the
board's `soundfiles-speed`.
