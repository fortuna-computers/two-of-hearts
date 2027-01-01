# Full test battery, 2027-01-01

Commit tested: 22b6c260 (master, `make test-all`, run by the queue).

Four of the five suites did not build, so none of their tests ran. Not flakes: the same error on a rerun of the board's build step, alone.

- `test` (PC): build failed. `make: No rule to make target 'test/sound-files/heatwave-cruise.mod', needed by build/pc/test/programs/soundfiles-speed.o`. Expected: build. Seen: the file is missing. Real.
- `test-threads` (PC): same error, same file. Real.
- `test-memory` (PC, with memory checks): same error, same file. Real.
- `nano-test` (board): same error from `make nano-tests`, before any flash. The board was not flashed. Real.
- `test-small`: passed, 2 of 2.

Cause: `.gitignore` line 46 (`*.mod*`) keeps `test/sound-files/*.mod` out of git, and those files are not on this computer. Already in `.claude/OPEN_QUESTIONS.md` ("Where are 10.4's `.mod` files?"). Not fixed here: the fix is a `.gitignore` exception and committing the files, which is Andre's decision.
