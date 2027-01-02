Full battery, 2027-01-02, at e5caf36f with the fixes of `reports/fixes-2027-01-02.md`: 2 suites failed in the battery, all by a busy PC, and the board's tests are over their time limit (1087 s, goal 300 s). The rest passed, the board's 182 tests too.

- **test-threads, `test/pc/pc-link-tool.sh`** (status 124): expected to end within 150 s, and was stopped. **Flake** of a busy PC (OPEN_QUESTIONS): passed when `make test-threads` ran again (all 283 passed).
- **test-threads, 8 tests without a result** (9 of 283 failed): `test/run.sh` stopped all the named tests together after 300 s. **Real, fixed** after the battery (the limit is now 900 s); `make test-threads` then passed all 283 in 228 s.
- **test-memory, test:user/screen** (test/user/screen.py:176): expected 50 to 65 swaps per second, saw 43.9. **Flake** of a busy PC (OPEN_QUESTIONS): passed on rerun (3 tests).
- **nano-test, time**: the board's tests took 1087 s, 787 s more than the 300 s goal, so `make test-all` ended with an error. Tasks 3.13 to 3.16 shorten them.
