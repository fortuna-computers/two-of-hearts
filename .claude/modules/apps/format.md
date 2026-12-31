# format

Kshell's command that prepares a card as FAT32 or exFAT. General decisions: DECISIONS "No `/mounts`: `format` and `repair` are commands of kshell".

Two parts, both in `kshell/`: the formatting code (11.1.1), which knows only sectors, and the command around it (11.1.2.3), which asks for confirmation, ends the OS (DECISIONS "`format` and `repair` end the operating system"), gives the code the card's sectors and talks to the user. Why: the first can be tested alone, on images.

## Code map

How it works: `doc/internals/format.md`.

| File | What it has |
|---|---|
| `kshell/format-card.h`, `format-card.c` | `format_card`, and the functions that FatFs calls: the old tables cleared first, the flushes, the first error kept |
| `kshell/format-fatfs.h`, `format-fatfs.c` | The second copy of FatFs, with `f_mkfs` and its functions renamed |
| `kshell/commands-format.c` | The command: finding the card, the rehearsal, the question, the end |
| `kshell/alone.c` | `kshell_be_alone`, which ends the OS; `kshell/crash.c` uses it too |
| `test/pc/format.c` | The tests of the formatting code, on images |
| `test/pc/kshell-format.c` | Those of the command, with a user of an emulator |

## Decisions

- **2026-12-28, The formatting code (11.1.1).** (Andre, Claude's picks.)
  - It is FatFs's `f_mkfs`, from the same `third_party/fatfs/`: a file of `kshell/` includes `ff.c` a second time, with formatting on and its functions renamed. Why: one copy of the source, and fs knows nothing of kshell nor shares variables with the formatting. (Looked at again and kept on 2026-12-28, now that the code is linked with the kernel.) Rejected: formatting on in the kernel's copy, with a fifth drive that fs passes on to kshell.
  - It gets the card as fs's `Sectors` (`kernel/fs/sectors.h`), and uses nothing else of the kernel's cards. Why: the tests give it an image, the command gives it the card, also after a crash; and a struct of its own would be the same one again.
  - A read-only card is refused here too, though the command checks it before asking.
  - Its tests are only on the PC; a real card is formatted for the first time in 11.1.2. Why: it knows only sectors, which are the same on both.
  - Without a choice, up to 32 GB is FAT32 and above is exFAT. Why: as cards are sold.
  - The whole card becomes one partition, in an MBR table; other partitions are lost. Why: fs uses only one.
  - It is quick: old contents aren't erased, and bad sectors aren't searched for.
  - The old partition table is cleared first and the new one written last. Why: a card pulled out halfway appears as unformatted, never as half good.
  - FAT32 has two copies of its table. Why: the second helps after damage; FatFs makes one if not told.
  - Files start at a multiple of 4 MB (FAT32) or 16 MB (exFAT). Why: flash is erased in large blocks, and writes that match them are faster.
  - Refused: a card too small for the format, or of 2 TB or more. Why: the partition table and our FatFs count sectors in 32 bits.
  - (2026-12-30, Claude.) Without memory to work with, `format_card` is an error. Why: `f_mkfs` would allocate it, which can't be done after a crash.
  - No name (label) for the card. Why: `f_mkfs` doesn't write one. Another task if Andre wants it.
- **2026-12-28, The small choices of `format` and `repair` (11.1.2, 11.2).** (Andre, Claude's picks.)
  - `format sd` chooses the format by size; `format sd fat32` and `format sd exfat` force one.
  - The question shows the card's size, format and name, and says that the computer will restart afterwards.
  - `format` needs the word `yes`, `repair` only `y`. Why: `format` erases everything.
  - `-y` skips the question, as in `format -y sd`. Why: tests and scripts.
  - Before the question: no card, a read-only one, a PC folder in the emulator, or one that `repair` doesn't know yet (exFAT) is an error, and the OS goes on.
  - They show their progress, and can't be cancelled.
  - `repair` stops at an error, says what it had already fixed, and leaves the "not finished" mark.
- **2026-12-30, How `format` ends the OS and reaches the card (11.1.2).** (Andre, Claude's picks.) `repair` (11.2) does the same, after fs has saved.
  - The OS ends as in a crash: every other thread is frozen where it is, and kshell uses the card's crash calls. Why: one path with or without a crash, so each `format` also tests the one for after a crash; and nothing can interfere. The cost: the keyboards are frozen too, so the last key, to restart, comes from the terminal or the cable, or one uses the reset button. Rejected: an orderly stop with the drivers alive (two ways to reach the card, and code to stop each module).
  - A third crash call, `crash_disk_describe`, asks the card itself for its size and name. Why: a wrong size would write a broken format, and the card may have been swapped. Rejected: what fs remembers, from a kernel that just crashed.
  - (11.1.2.1) The crash `read` and `write` give `ERROR_GONE` when the driver isn't running, as `describe` does. Why: the Nano's card already does this.
  - The formatting code first runs against nothing, only counting. Why: a refused size is known while the OS is alive, and the progress can be a percentage.
  - After the freeze the card is asked again who it is; another one isn't formatted.
  - After an error a key restarts too, as after a success.
  - A script needs `-y`, gets the result as the answer, and then gives `restart` itself. Why: nobody is there to press a key.
  - Only `sd` for now, since there is one slot.
  - Developing it erases the card that is in the board, without asking Andre again.
