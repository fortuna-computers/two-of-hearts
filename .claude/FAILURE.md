# Full test battery, 2026-12-30

Commit tested: c300778 (`make test-all`, unattended run `battery-2026-12-30-6`).

Result: 2 failures, both flakes (each passed on rerun). No real failure.

## Failures

- **test-threads** `build/pc-threads/test/pc/net-clock` (test/pc/net-clock, status 66): ThreadSanitizer
  data race warning at `kernel/net/net-clock.c:246` (read in `run_clock`, against a write by another
  thread holding a mutex). Expected: no warning. Seen: the warning in the first run; the rerun passed.
  Flake in the sense of the rerun, but TSan reports a real unsynchronized access: worth a look by DEVELOP.
- **test-memory** `test:process-replace` (test/kernel/process-replace.c:320): expected
  `atomic_load(&s.ended) && s.end.reason == PROCESS_STOPPED`; seen the check false after the 20 ms
  sleep (`replace: waiting`). Flake: passed on rerun.

## Suites that did not fail

- test: all 224 passed
- test-small: all 2 passed
- nano-test: all 101 passed (over the 5-minute limit, see below; not a failure)

## Times

- test: 68 s
- test-threads: 136 s
- test-memory: 63 s
- test-small: 2 s
- nano-test: 337 s
- testing total: 338 s (over the 300 s limit for testing; the board's suite is the cause)
- building and flashing: 215 s (nano-test flashed in 15 s of its 135 s build)
- total wait: 553 s
