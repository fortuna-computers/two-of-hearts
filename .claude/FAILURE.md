Full battery on 2026-12-30 at 53654cb (`make test-all`, then `BOARD_OWNER` run of `make nano-test`, then `TESTS=crash` rerun). Not green: the board's suite stopped at its 300 s limit, and one real flake.

- `make test` (174), `make test-threads` (164), `make test-memory` (172), `make test-small` (2): all passed.
- `make nano-test` (113): first run `1 of 113 failed`, stopped after 300 s, its limit, with 97 passed, 1 failed and 15 not run (all `crash:`).
  - Failed: `crash:abort` (test/nano/crash.c:374), "no result in time" after 1.1 s. The board printed the expected CRASH report for `abort()`, then the test got no result in time. Flake: it passed on rerun.
  - Rerun `TESTS=crash` (the whole file): all 22 passed in 59 s, including `crash:abort` and the 15 that were not run.
  - Seen before, once, at ff9f4e8 (the earlier report, in git history).
- Not a failure, but to watch: the board image is 0x1ff280 bytes of a 0x200000 partition (0xd80 bytes free). The next change that grows the test firmware will not fit.
- Not a failure: a Kconfig warning from `esp_hosted` (`TINYUSB_NET_MODE` without a prompt) in the nano build.
