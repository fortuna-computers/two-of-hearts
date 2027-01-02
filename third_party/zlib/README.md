# zlib

Compresses and takes out (deflate, and the files of `gzip`), by Jean-loup Gailly and Mark Adler. `programs/gzip/` has it
inside; `programs/tools.mk` says which files and with what options.

- Version: 1.4, https://zlib.net/zlib-1.4.tar.gz, sha256
  `02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584`. Taken from Ace of Clubs' `sdk/zlib/`, and compared
  with that archive on 2027-01-02.
- License: `LICENSE`, zlib's.

Unchanged: `zlib.h` and `zconf.h` are in `include/`, the other `.c` and `.h` of its main folder in `src/`. Left out:
`contrib/`, `examples/`, `test/`, `doc/`, the build files, and those of other systems.

To update it, copy the same files again from a newer version, and run `make test`, whose `user/tools-gzip` compares it with
Python's.
