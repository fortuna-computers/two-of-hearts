Full battery on 2026-12-29 at 27328fe with the fixes of `fixes-2026-12-29` (`make test-all`, unattended). Not green: the board's suite doesn't fit its limit.

- `make test` (158), `make test-threads` (148), `make test-memory` (156), `make test-small` (2): all passed.
- `make nano-test` (115): real, stopped after 301 s, its limit of 300 s, with 99 passed and 16 not run (all `crash:`). Those 16 passed when run alone right after (40 s). See OPEN_QUESTIONS, "no longer fit their 5 minutes".
- Flakes of the board not seen in this run, not fixed (OPEN_QUESTIONS): `crash:frozen-core1` (load fault reading the heap's lock after a crash, once in 7 runs) and `crash:abort` ("no result in time", once, at ff9f4e8).
