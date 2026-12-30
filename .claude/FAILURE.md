Full battery on 2026-12-30 at 59a9189 (`make test-all`). Not green in the first run: 2 flakes that passed on rerun, and the board's suite stopped at its 301 s limit before `crash:handler-stack`, which passed when run alone. No real failure.

- `make test` (177): 1 failed, a flake. `test/pc/emulator.sh`: expected `pc-link: PC gone: said goodbye`, saw `PC gone: silent` after 5 s. Passed on rerun.
- `make test-threads` (166): 1 failed, a flake. `test/kernel/drivers.c:579` (`!atomic_load(&stopped)`), `:585` (`events`), `:594` (`counts`), after several "not answering" / "bus failed" errors in drivers `bad`, `screen`, `rtc`, `bus`, `codec`. Passed on rerun alone (`test:drivers`).
- `make test-memory` (175): all passed.
- `make test-small` (2): all passed.
- `make nano-test`: stopped after 301 s, its limit; not run: `crash:handler-stack`. The 27 tests before it all passed. `crash:handler-stack` passed when run alone on the board (6.1 s). The limit is a decision of Andre's (OPEN_QUESTIONS).
