# Full test battery, 2027-01-01

Commit tested: 19bee757 (`make test-all`, run by the queue, battery-2027-01-01-4).

Result: 2 failures, both flakes (each passed on rerun). Nothing real.

- `nano-test` (board), `posix-threads` (test/kernel/posix-threads.c): "no result in time, 31.4 s". Rerun alone on the board: ok, 18.9 s. Flake.
- `test-memory` (PC), `raw-card` (test/kernel/raw-card.c:351): "cards: failed: not answering", then `block_open("/sd/turns", ...) == OK` failed. Rerun alone: ok. Flake. The same test failed once in `make test-threads` on 2027-01-01 (OPEN_QUESTIONS, 8.2.1.2).

Suites:
- test: all 266 passed, 100 s
- test-threads: all 251 passed, 183 s
- test-memory: 1 of 263 failed, 97 s
- test-small: all 2 passed, 1 s
- nano-test: 1 of 150 failed, 652 s

Times: testing 654 s (over the 300 s goal; the board's list is 652 s), building 310 s, total 964 s.
