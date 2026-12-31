# Test battery: 2026-12-31, commit cbead3a

`make test-all` on cbead3a. Result: 1 failure, a flake (passed on rerun), no real failure.

## Failures

- **test/pc/pc-link.py:306** (suite `test-threads`, `test/pc/pc-link.py`, test `test_kshell_script`)
  - Expected: the lines of `kshell log` equal the last lines of the computer's log (`computer.log[:before][-len(lines):]`).
  - Seen: the check failed at 0.009 s into the run, on the PC, 32 MB.
  - Flake: yes. Rerun of the same file with the same thread build: `ok test/pc/pc-link.py`, 19 s, all 1 passed.

## Passing suites

- test: all 230 passed
- test-memory: all 228 passed
- test-small: all 2 passed
- nano-test (board): all 105 passed
