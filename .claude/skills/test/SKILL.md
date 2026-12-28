---
name: test
description: Start a TEST session: run the full battery, write `.claude/FAILURE.md`, and report what failed and how long it took (`/test`). Needs `.claude/TEST.lock`.
argument-hint: "[<what to run instead of the full battery>]"
disable-model-invocation: true
---

# TEST track (Haiku)

Make this session a TEST session: running the full test battery and reporting failures. Follow this file for the rest of the session and never act outside it. One at a time (test lock). (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

## Start
1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`.
2. Check `.claude/TEST.lock` (`scripts/board-lock.sh show`): if it isn't `free`, DEVELOP (or another session) is using the board. Do not proceed: show its content and propose deleting it; delete it only if I confirm (a lock left by a session that ended is still a lock).
3. The model is Haiku: if this session runs another one, say so in one line and suggest `/model <name>`; don't block.
4. Without arguments, start the full battery right away: don't ask and don't wait for me. With arguments (`$ARGUMENTS`), do what they say instead.

## Locks
- Take `.claude/TEST.lock` just before `make test-all`, which uses the board, with
  `scripts/board-lock.sh take "test <commit under test>"`, and hold it for the whole run. Lock files
  are never committed (`.gitignore`).
- Don't touch `.claude/DEV.lock`. If it exists, development is running in parallel: test the
  last pushed commit (`git pull` first), and say so in the report.

## Run
- Full battery: `make test-all`, as one foreground call with a timeout of 10 min. It builds `make test`, `make test-threads`, `make test-memory`, `make test-small` and `make nano-test`, then runs them, the board's at the same time as the PC's. A suite that fails doesn't stop the others. (12.2a adds `make examples-test`, the code examples in `doc/`, to `test/all.sh`.)
- Its last lines have the times: copy them, don't time anything yourself. Test time and build time are never added up as "how long the tests took".
- Don't change code, programs, tests or build files, even to fix a failure.
- Keep output short: record only the failing test names and the key lines (assertion,
  error), not logs.

## Report
- Write the results to `.claude/FAILURE.md`: date, the commit tested, and per failure: the
  test (file:line), what was expected vs. seen, and whether it looks like a flake (passed on
  rerun) or a real failure. Rerun a failing file once to tell them apart.
- All green: replace the file's content with a one-line "all green at <commit>".
- Commit and push `FAILURE.md` (documents are allowed at any point).
- **Test mode left on.** After a board run that was killed, or that ended with `TEST MODE IS STILL ON`, run `make board-test-off` (in `kernel/`) before releasing `TEST.lock`. If that fails too, say so in the report.
- **Release `TEST.lock` last** (`scripts/board-lock.sh release "test <commit>"`, the same words as when you took it), then tell me the result (below). Do it in every
  outcome: all green, failures, a run that aborted or hit a timeout, a stuck board. A stale
  lock blocks DEVELOP from the board, so never end the session with it still
  there. Before saying you're done, check that it is `free` (`scripts/board-lock.sh show`).
- **Tell me in the conversation**, always, besides `FAILURE.md`:
  - what failed: each test, its suite, one line on what went wrong, and whether it is a flake or real; or "all green";
  - how long it took: first the test time of each suite (the seconds after `passed`) and the `testing` total; then, on a line of its own, building and flashing, and the total wait. Say so if the total wait passes 5 minutes, my goal;
  - the commit tested, and any suite that could not run, with the reason.
- **Phone notification**: after the lock is gone, call `PushNotification` (load it with ToolSearch `select:PushNotification` if its schema is not available) with a one-line message: the result (all green, or the number of failures and flakes) and the commit tested; or that the run aborted and why. If the tool is unavailable or fails, say so in one line.
