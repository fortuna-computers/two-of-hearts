# settings

`/settings`: what the user wants the computer and its programs to do, kept through restarts. Defaults come from `/rom/settings`, the user's values are in `/sd/settings`. Tasks 7.10.1 (the two layers), 7.10.2 (`/settings/secrets`), 7.10.3 (what kernel modules use, and the time zone).

The design is in `design.md` "Settings", and its decisions in DECISIONS, the entries with (7.10). Here only what came with the plans.

## Code map

How it behaves: `doc/internals/settings.md`.

| File | What it has |
|---|---|
| `kernel/settings.h` | All that others call: `settings_init`, and what modules and the start use |
| `kernel/settings/modules.c` | What modules use of `/settings/system`: reading, the values that wait, the thread that saves them |
| `kernel/settings/settings.c` | `/settings`: the databases that are open (`Item`), when they are loaded and saved, the folder, the part |
| `kernel/settings/layers.h`, `layers.c` | Only trees: combining the two layers, and translating changes of the whole to changes of the user's |
| `kernel/settings/user-file.h`, `user-file.c` | The file in `/sd/settings`: looking, reading, saving, the encrypted one too |
| `kernel/settings/secrets.h`, `secrets.c` | Encrypting and decrypting, only bytes, and the key in the NVRAM |
| `kernel/stored.h`, `stored.c` | The NVRAM for all the kernel's modules (`doc/internals/stored.md`) |
| `third_party/monocypher/` | The encryption, unchanged (its README) |
| `rom/settings/system` | The defaults of the system: the time zone |
| `test/kernel/settings-modules.c` | Reading, late saves, the stop, with a card and without |
| `test/kernel/settings-layers.c` | Each rule and each kind of change, on trees. Only in the emulator |
| `test/kernel/secrets.c` | The encryption, with a public example. Also on the board |
| `test/kernel/settings-secrets.c` | `/settings/secrets`, with a card in memory and an NVRAM that is a variable. Also on the board |
| `test/kernel/settings-tests.h` | What the two tests of the module share: files, the log, the card |
| `test/kernel/settings.c` | The module, with a card in memory and the defaults of `test/make-rom.sh` |

## Decisions

- **2026-12-28, Monocypher encrypts the secrets (7.10.2).** (Andre.) Version 4.0.3 in `third_party/monocypher`, `crypto_aead_lock` and `crypto_aead_unlock`. Why: one C file with a free license, the same code on the Nano and in the emulator, and its seal tells a wrong key or a damaged file from a good one. The cost: one more library to keep. Rejected: mbedTLS (comes with IDF, but is large, has two versions to keep in step, and must be installed wherever the emulator runs); our own code (mistakes in encryption don't show in tests).
- **2026-12-28, Kernel modules use seven functions of `settings` (7.10.3).** (Andre.) `settings_register`, and a read and a late save for numbers, true/false and text. Why: the start and the 2 seconds of waiting are written once; a module has no timer and knows nothing of files. The cost: a save that fails can only go to the log, since the call has returned. Rejected: each module using the `db_` calls with a timer of its own.
- **2026-12-28, The plan of `settings` (7.10).** (Claude's picks, Andre agreed.)
  - The time zone is `time_zone = "-03:00"` under `[system]`, a fixed difference from UTC, without summer time. The default is `"+00:00"`.
  - Names in `/settings`: letters without accents, digits, `-`, `_` and `.`; capitals count as small letters. Why: a FAT card doesn't tell them apart, so one file would be two databases.
  - Listing `/settings` gives the names in either folder, and always `system` and `secrets`.
  - In the folder `/settings` a database can only be removed, which brings its defaults back.
  - A file is read into memory and closed. Why: `system` always has `/settings/system` open, and a card with an open file can't be unmounted.
  - A file changed directly in `/sd/settings` is seen the next time that somebody opens its database in `/settings`.
  - Links in `/sd/settings` are ignored. Why: one could lead back to `/settings`.
  - `unset` of a key that has only its default does nothing, and isn't an error.
  - Changing an item of a default list copies the whole list to the card.
  - Without a card, saving is a new error, "no card to save the settings on".
  - A late save that fails goes to the log and isn't tried again; the module keeps its value until the restart.
  - The key of the secrets is made at the first save, not at the first read. If the NVRAM fails, so does the save.
- **2026-12-29, What building `/settings` settled (7.10.1).** (Claude.)
  - A move to another database sends its copies before it takes the lock of the one they leave (`db-move.c`, `flush` in `database.c`). Why: saving `/settings/x` needs the lock of `/sd/settings/x`, so a move between the two would take it twice.
  - Whether a file is the one that was read is told by its card, date and size, and never while the clock isn't set. Why: then all dates are the same, and a change of the same size would be missed. The cost: it is read at each opening.
  - Subscribers hear of a file read again only if something in it changed.
  - A file whose text is a list or a single value counts as broken: settings have names.
  - A name can't begin or end with a dot. Why: FAT drops a dot at the end.
- **2026-12-30, What building `/settings/secrets` settled (7.10.2).** (Claude.)
  - An NVRAM that fails while reading gives an empty database, as a wrong key does, but the file is read again at the next opening. Why: the key may be back, and the file is the same.
  - A file that can't be decrypted counts as an error of the part, with `ERROR_BAD_TEXT`, as any broken file. Why: kshell's `check` then shows it, without a new error; the log has the reason.
- **2026-12-30, What building the settings of modules settled (7.10.3).** (Claude.)
  - Each save opens `/settings/system` again, and the one that stays open is only for reading. Why: a value equal to the present one is left out, and with another card in, the present one would be that of the card before.
  - A value that can't be set, such as `audio/volume` where the user wrote `audio = 5`, doesn't stop the others of the same save.
  - A value of another type, or a text too long, goes to the log, besides giving the default. Why: no silent failures.
  - All that is called from outside is in `kernel/settings.h`; `kernel/settings/settings.h` is gone. Why: a file in `kernel/settings/` would find the nearer of two headers with one name.
  - The tests run only in the emulator. Why: they check only software, and the board's suite is at its limit of time.
