# introspection

Kernel calls for debugging: the values and actions of all parts, for one program in the GUI and for the PC link. Design: `design.md` "The module `introspection`". Reference: `doc/internals/introspection.md`.

## Code map

| File | What it has |
|---|---|
| `kernel/introspection.h` | the structs, for the kernel, programs and the PC |
| `kernel/introspection.c` | `introspect`: checks the request, then one function for each operation, over `part.h` |
| `kernel/process/calls.c` | `call_introspect`: checks the addresses that a program gives |
| `test/programs/start.c` | `introspect` for programs, until the SDK exists |
| `test/kernel/introspection.c` | all the operations and refusals, on fake parts; also on the board |
| `test/pc/introspection.c` | the emulator's real parts fit in the structs |
| `test/kernel/introspection-programs.c` | the programs `test/programs/introspect*.c`, with a driver that isn't real; also on the board |

## Decisions

- **2026-12-27, Requests and answers are flat structs (7.18).** (Andre.) Fields of fixed size, no pointers, and the same layout on the Nano (32 bits) and on a PC (64 bits), so `pc-link` sends the same bytes that a program gives and gets. Why: one definition for both users, and a new operation costs the link almost nothing. The cost: texts have a maximum length, and answers carry empty space. Rejected: ordinary structs with pointers, which the link would convert, a second format to document and test; answers as text, which every program would have to parse.
- **2026-12-27, Small choices (7.18).** (Claude's picks, Andre agreed.)
  - One kernel call, `introspect`, with the version, the operation, and the address and size of request and answer. Six operations: describe a part, a value, an item of a list or an action; change a value; run an action.
  - Lists are gone through by number, until "there is no such one"; what is known is asked for by name.
  - Two new errors: `ERROR_NOT_FOUND` and `ERROR_OTHER_VERSION`. A program of another version isn't ended, so that it can say what is wrong.
  - Names have up to 32 bytes, texts of values 64, help 128, answers 256; items up to 16 fields. A longer text is cut and ends in "...". A test over the emulator's real parts finds what is too long, not a check at the start.
  - What isn't normal comes marked, with the reason as text. No operation checks everything.
  - Nothing works after a crash: kshell reads the tables itself.
  - It isn't a part: it keeps nothing that could be shown.
- **2026-12-27, Small choices of the code (7.18).** (Claude.)
  - An answer at an address where its struct can't be is `ERROR_BAD_REQUEST`, as a wrong size is: the kernel would write 64-bit numbers there.
  - All 8 texts of a request must end with a zero, also those that `texts_count` doesn't count: what isn't used is zero, so anything else is a mistake.
  - A refused change always says why in its answer, so that a program needn't make the sentence.
  - In the test programs `introspect` is in `start.c`, not in `program.h`: `introspection.h` already declares it, for the kernel and programs alike.
