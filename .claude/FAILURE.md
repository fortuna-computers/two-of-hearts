Full battery, 2027-01-02, at 3ab2523d: 1 failure, a flake (passed on rerun), and the board's tests over their time limit (1084 s, goal 300 s). The rest passed.

- **test-memory, test:user/tools** (test/user/tools.py:109, `bc_waits`): `ls /proc | wc -l` before and after `bc` gave different counts (the PC's process count changed during the run). Expected the same count, saw 1 more. **Flake**: passed on rerun (`test:user/tools`, 18 tests, 26 s).
- **nano-test, time**: all 182 board tests passed, but `make test-all` stopped with an error because the board's tests took 1084 s, 784 s more than the 300 s goal. That is a time limit, not a failing test (see `reports/3.12.md`, task 3.13 to 3.17).
