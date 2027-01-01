# Full test battery: 2027-01-01

Commit tested: aeddc307 (origin/master, in a worktree of its own).

Result: no real failure. 2 flakes, both passed on rerun (1 run each, 3 runs for the threads one):

- test-threads: `test/kernel/bluetooth-first.c:135`, `failed: is_pairing_with(number) && state_is(number, "pairing")`. Rerun passed 3 of 3. Flake.
- test-memory: `test/kernel/pty-programs.c:50`, `failed: s->end.reason == PROCESS_STOPPED`. Rerun passed (with `MEMORY_CHECKS=1`). Flake.

Suites: test 247 of 247 passed; test-small 2 of 2; nano-test (the board) 133 of 133.

Board's suite over the 300 s goal: nano-test 525 s. Testing total 527 s.
