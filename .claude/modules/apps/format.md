# format

Kshell's command that prepares a card as FAT32 or exFAT. General decisions: DECISIONS "No `/mounts`: `format` and `repair` are commands of kshell", "The raw card can be written only while its files are not mounted".

Two parts, both in `kshell/`: the formatting code (11.1a), which knows only sectors, and the command around it (11.1b), which asks for confirmation, ends the OS (DECISIONS "`format` and `repair` end the operating system"), gives the code the card's sectors and talks to the user. Why: the first can be tested alone, on images.

## Open design questions

- What happens when `format` or `repair` finishes: the computer restarts by itself, or kshell stays until a key.
- Whether they also work after a kernel crash.
- What is saved before the OS ends: changes that fs hasn't written to the card yet.

## Decisions

- **2026-12-28, The formatting code (11.1a).** (Andre, Claude's picks.)
  - It is FatFs's `f_mkfs`, from the same `third_party/fatfs/`, compiled a second time with formatting on. Why: one copy of the source. (Chosen when `format` was a program; now that its code is linked with the kernel, the plan session looks at it again.)
  - It gets the card as functions and uses no kernel code. Why: the tests give it an image, the command gives it the card.
  - Without a choice, up to 32 GB is FAT32 and above is exFAT. Why: as cards are sold.
  - The whole card becomes one partition, in an MBR table; other partitions are lost. Why: fs uses only one.
  - It is quick: old contents aren't erased, and bad sectors aren't searched for.
  - The old partition table is cleared first and the new one written last. Why: a card pulled out halfway appears as unformatted, never as half good.
  - FAT32 has two copies of its table. Why: the second helps after damage; FatFs makes one if not told.
  - Files start at a multiple of 4 MB (FAT32) or 16 MB (exFAT). Why: flash is erased in large blocks, and writes that match them are faster.
  - Refused: a card too small for the format, or of 2 TB or more. Why: the partition table and our FatFs count sectors in 32 bits.
  - No name (label) for the card. Why: `f_mkfs` doesn't write one. Another task if Andre wants it.
