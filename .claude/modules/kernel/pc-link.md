# pc-link

The board's side of the PC link, and the packet code that both sides use. The whole design: `design.md` "PC link". The protocol: `doc/internals/pc-link.md`, from 3.2a on.

## Code map

3.2a creates it, and each later task adds its files.

| File | What it has |
|---|---|

## Decisions

- **2026-12-27, One packet code, in C, for both ends (3.2).** (Andre.) The board, the emulator and the PC tool use the same files. Why: resending is where bugs hide, and this way the tests with damaged data check the code that both ends really run. The cost: nobody writes a second version from the document, so a gap in it could go unnoticed; packets written out byte by byte in it, compared by a test, make up for part of that. Rejected: a second version in Python. The language of the PC tool and of the tests that run from the PC is left for the plan of 3.6a: C code can be used from C and from Python (`ctypes`), and the calls those tests make don't exist yet.
- **2026-12-27, The packet code only calculates (3.2).** (Andre.) It opens nothing, waits for nothing, has no thread, no lock and no clock. Its caller gives it the bytes that arrived and the present time, and asks what to send and when to come back ("sans-IO"). Why: tests play seconds of silence and damaged packets in an instant, always in the same order, and the same code serves a cable, a socket and a Linux port. The cost: a loop in each of the three callers. Rejected: code with its own thread that gets functions to read, write and wait.
- **2026-12-27, Small choices of the packet code (3.2).** (Claude's picks, Andre agreed.)
  - It is in `kernel/pc-link/`, where the module goes later. It uses nothing else of the kernel but the CRC-32, which leaves `rom.c` for a file of its own, so that there is one.
  - A packet carries one message, up to 4,096 bytes plus 128 for the request itself. Why: a piece of a file can be a full 4 KB.
  - At most 8 packets on the way in each direction, in place of 32 KB: simpler, and nearly the same.
  - After a lost packet, all that follow it are sent again. Why: the receiver never puts packets in order. It costs up to 0.1 s for each loss, and losses are rare.
  - A packet is confirmed when the receiver takes its message, not when it arrives. Why: a slow card slows the sender down, and nothing overflows.
  - With no news for 200 ms the sender asks what arrived, and resends only from there. Why: bytes never overtake each other on the cable, so the answer is exact, and a slow receiver causes no useless resending.
  - The PC chooses a random number for each connection, and every packet has it, so those of an earlier one are ignored.
  - A "pause" packet, sent before kshell opens: the other side waits without counting the silence. The next packet of any kind ends the pause.
  - A "goodbye" packet, so that a normal end is noticed at once.
  - Half a packet cut by a crash: the PC side throws away the broken part and shows the text after it. The board's side throws all of it away, because there text is keys for kshell.
  - The tests also run on the Nano, except the long one with random damage.
