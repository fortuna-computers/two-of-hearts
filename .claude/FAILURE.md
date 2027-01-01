# Full test battery, 2027-01-01

Commit tested: 791dd924 (origin/master). `make test-all` ran to its end; `make` exited with an error because the testing time (840 s) and the board's tests (838 s) are over the 300 s limit.

Three failures. All three are flakes: each failing test passed when run again alone.

- **test-threads** `build/pc-threads/test/pc/kshell-screen`: `test/pc/kshell-screen.c:700`, expected `search_is("done")`, seen not found. Flake (passed on rerun).
- **test-threads** `build/pc-threads/test/pc/kshell-network`: `test/pc/kshell-network.c:269`, expected "4 sent, 4 answered: least 0." and " ms, average 0.", seen neither. Flake (passed on rerun).
- **nano-test** `audio-speed`: crashed after 11.9 s, `test/nano/audio-speed.c:257` `disk_read(...) == OK` and `:256` `device_begin(d) == OK` failed. Flake (passed on rerun, 13.5 s).

Times (from `make test-all`):

- test 106 s, test-memory 114 s, test-small 2 s, test-threads 205 s, nano-test 838 s
- testing 840 s, building 371 s (nano-test's build 183 s, of which flashing 23 s), total 1211 s
- Goal of under 5 minutes of testing: not met. The board's tests alone take 838 s.
