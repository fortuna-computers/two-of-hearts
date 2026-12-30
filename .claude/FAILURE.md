Full battery on 2026-12-30 at 22a0554 with the fixes of `fixes-2026-12-30` (`make test-all`, then `make nano-test TESTS=crash`). Not green: the board's suite stops at its 300 s limit. No test failed.

- `make test` (174), `make test-threads` (164), `make test-memory` (172), `make test-small` (2): all passed.
- `make nano-test` (113): stopped after 301 s, its limit; none failed; not run: `crash:abort`, `crash:interrupts`, `crash:log`, `crash:lines`, `crash:lines-log`, `crash:lines-packet`, `crash:sending`, `crash:core1`, `crash:relock`, `crash:unlock`, `crash:two`, `crash:frozen`, `crash:frozen-core1`, `crash:sound`, `crash:handler`, `crash:handler-stack`.
  - Run apart, `TESTS=crash`: all 22 passed in 59 s. The limit is a decision of Andre's (OPEN_QUESTIONS).
- Not a failure, but to watch: the board's test build nearly fills its 2 MB partition (OPEN_QUESTIONS).
