Full battery on 2026-12-30 at 3e9614f with the fixes of `fixes-2026-12-30-2` (`make test-all`). Not green: the board's suite stopped at its limit.

- `make test` (177), `make test-threads` (166), `make test-memory` (175), `make test-small` (2): all passed.
- `make nano-test`: stopped after 301 s, its limit; not run: `crash:handler-stack`. None of those that ran failed. `TESTS=crash`, run apart, passed 22 of 22, `crash:handler-stack` among them. A real failure of the suite's length, not of a test (OPEN_QUESTIONS).
