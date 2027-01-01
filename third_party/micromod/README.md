# micromod

The ProTracker replayer, by Martin Cameron. Only `library/soundfiles/mod.c` uses it, which includes `micromod.c`.

- Version: commit `83b5d9aebddb528ea177e115b0afed5d75f6b92a` of https://github.com/martincameron/micromod (master,
  2026-12-14), the folder `micromod-c/`, taken from Ace of Clubs' `sdk/mod/`.
- License: `LICENSE`, BSD-3.

`micromod.c` and `micromod.h` are the author's: don't edit them. `micromod.c` isn't compiled by itself, since a seek
needs its static functions. The rest of the project (player, tests) is left out. To update it, copy the two files again
from a newer commit and run the tests of `soundfiles`, also the board's `soundfiles-speed`.
