# `/settings/secrets`, encrypted on the card (7.10b)

Goal: `/settings/secrets` is a database like the others, but its file in `/sd/settings` is encrypted with a key kept in the NVRAM. After 7.10a.

Decisions: DECISIONS "`/settings/secrets` is encrypted on the card", "The small choices of `settings`"; `modules/kernel/settings.md` "Monocypher encrypts the secrets", "The plan of `settings`".

## The library

`third_party/monocypher`: `monocypher.c`, `monocypher.h` and the license of version 4.0.3, unchanged, from https://monocypher.org/download/monocypher-4.0.3.tar.gz (SHA-256 `8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66`, taken from that download on 2026-12-28, not compared with another source). Nothing of `src/optional`. A `README.md` as that of `third_party/fatfs`. Add the folder to the Makefile (`:15`, `:62`; `:24` already silences warnings) and `platform/nano/kernel.cmake` (`:14`, `:22`).

## The file

| Bytes | What |
|---|---|
| 8 | `2hSecr01`: what it is, and its version |
| 24 | the nonce, from `random_bytes`, new at each save |
| 16 | the seal (`mac`) |
| the rest | the TOML text, encrypted |

The first 8 bytes are given to `crypto_aead_lock` as `ad`, so they are sealed too.

## How

- `kernel/settings/secrets.h`, `.c`: `secrets_encrypt` and `secrets_decrypt`, from bytes to bytes with a key given, and the key itself.
- `user-file.c` has a second way to load and save, used only for the name `secrets`:
  - Load: read the whole file through its resource, decrypt, `toml_read`.
  - Save: `toml_write` of the copy that step 2 of 7.10a's `update` changed, encrypt, `replace` (7.5a5) inside `resolver_begin` and `resolver_end`. Create the file first if it is missing, with `resolver_open` and `OPEN_CREATE`.
- `/rom/settings/secrets` doesn't exist, and isn't looked for.
- **The key**: 32 bytes, `secrets-key` in the NVRAM. Through `kernel/stored.h`, below; read at each load and save, not kept. Made with `random_bytes` at the first save, and written to the NVRAM before the file is.
  - Only `ERROR_NVRAM_NO_VALUE`, or a value of another size, means that there is no key. Any other error is the error of the save, and never makes a new key: the old one may still be there.
  - No NVRAM: `ERROR_GONE` at a save.
- **Can't be decrypted** (no key, a wrong seal, too short, other first bytes): an empty database, and one line in the log that says which of these. The next save makes a key if there is none, renames the file to `secrets.old`, replacing an earlier one, and writes a new one. If the key couldn't be read because the NVRAM failed, the file is not renamed and the save fails.
- An empty file: an empty database, nothing renamed.
- `list` of `/settings` always gives `secrets`, and not `secrets.old`; opening `/settings/secrets.old` is `ERROR_FILE_BAD_NAME`.
- `crypto_wipe` for the key and the plain text as soon as they aren't needed. No value and no key is ever logged, nor shown by a part.

## The NVRAM in the kernel (`kernel/stored.h`, `stored.c`)

A device type has only one module (`events_register`), and `bluetooth` (7.16a) needs the NVRAM too. So a small module registers `NvramEvents`, and the others call it:

```c
/* As those of nvram.h, on the computer's NVRAM. ERROR_GONE without one. From threads only. */
Error stored_get(const char *name, void *to, size_t size, size_t *got);
Error stored_set(const char *name, const void *from, size_t size);
Error stored_remove(const char *name);
```

It does `device_begin`, `device_end` and `driver_retry`, and nothing else. (`modules/kernel/bluetooth.md` "From the plans of `bluetooth`".)

## Tests

- `test/kernel/secrets.c`, both, only bytes: encrypt and decrypt, sizes 0, 1, 4,096 and 100,000; each byte of a small file changed, one at a time: refused; shorter by one; another key; two encryptions of one text differ. One known example of XChaCha20-Poly1305 from its public description, so that both platforms are right and not only equal.
- `test/kernel/settings-secrets.c`, both, with the platform's NVRAM or a fake driver as in `devices-other.c`: the value isn't in the card's bytes; read again after closing; another key: empty, the log, the save and `secrets.old`; the key erased; an NVRAM that fails to read, and one that fails to write: nothing on the card changed; no NVRAM; a full card; reading alone makes no key; removing `/settings/secrets`; the text through the resolver, edited.
- On the board, look at what the tests leave in the NVRAM: put back the key that was there.
- In the emulator, restart: the secret is still there.

`make test-all`.

## Documents

`doc/internals/settings.md`: the file, the key, what it protects and what it doesn't. `doc/user/settings.md`: a card moved to another computer loses its secrets, which are typed again; `secrets.old`. `doc/internals/emulator.md` if it lists what is in the folder `nvram`. Code map.
