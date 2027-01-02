Full battery at 75bec8f9 (2027-01-01): 1 failure, a flake. Board tests over the time goal (968 s, goal 300 s).

- test-memory, test:user/shell (test/user/shell.py:265): "TimeLimit: /proc/1/shared/pipe-3: nothing came in 60 s". Expected the pipe's output; the run saw none for 60 s. Flake: it passed on rerun (1 of 1, 7 s).
- Time: the board's suite (nano-test) took 968 s, 668 s over the 300 s goal. All 169 board tests passed.
