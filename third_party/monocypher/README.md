# Monocypher

The encryption of `/settings/secrets`, by Loup Vaillant. Only `kernel/settings/secrets.c` uses it: `crypto_aead_lock`
and `crypto_aead_unlock` (XChaCha20 and Poly1305), and `crypto_wipe`, which `kernel/settings/user-file.c` uses too.

- Version: 4.0.3, from https://monocypher.org/download/monocypher-4.0.3.tar.gz
  (SHA-256 `8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66`).
- License: `LICENCE.md`, the 2-clause BSD or CC0.

`monocypher.c` and `monocypher.h` are the author's, from `src/`: don't edit them. Nothing of `src/optional` is here.
What isn't used is left out by the linker on the board.
