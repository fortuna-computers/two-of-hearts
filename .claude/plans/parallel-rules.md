# The rules for parallel developments, the column Needs and the board's lock (6.9a)

Goal: the documents, skills and one small script that 6.9c (the new queue) builds on. The old queue (`queue.sh`) keeps working until 6.9c replaces it, so nothing here says yet that unattended sessions use worktrees.

Decisions: DECISIONS "Parallel developments (6.9)".

## 1. The column `Needs` in `TASKS.md`

- Every table becomes `| Task | Needs | Designed | Planned | Effort | Model |`. `Model` stays last: `queue.sh` reads the last column.
- The cell has task numbers separated by commas (`7.1, 7.8`), the word `Andre` when the task can't be done without him there, and any other thing in a few words (`the window manager`). Empty: nothing is needed.
- **When a number counts as done:** no open row is that task or a part of it, and `TASKS_DONE.md` has it or a part of it. A part is the number followed by a letter, or by a letter and a number (`7.5` -> `7.5a`, `7.5a2`; not `7.50`). So splitting a task doesn't change the rows that need it.
- Fill it from the "After ...", "Before ..." and "Needs Andre ..." texts of the rows, and from the dependencies in the plan files. Take those texts out of the rows; keep what says more than the dependency (why, or what Andre must do). Numbers already done may be left out. `Before 7.8` in the row of 7.5 becomes `7.5` in the row of 7.8.
- Rows whose texts need thought: 2.4e (a mouse that Andre doesn't have yet: `Andre`), 2.11 (`Andre`, by its text), 6.8 (`the window manager`), 7.4 and 7.5 (planned together; whoever plans them says which needs which), 7.17.
- Explain the column in the text at the top of `TASKS.md`, in two sentences, with the rule for a number above.

Another session may be changing `TASKS.md`: do this step in one go, right after a pull, and push it on its own.

## 2. `scripts/board-lock.sh`

```
board-lock.sh take "<who>" [MINUTES]   waits up to MINUTES (0 if absent) for the board, then holds it
board-lock.sh release "<who>"          gives it back; refuses if someone else holds it
board-lock.sh show                     who holds it, or "free"
```

- The file is `.claude/TEST.lock` of the main folder, found from any worktree: `$(git rev-parse --path-format=absolute --git-common-dir)/../.claude/TEST.lock`. In the main folder it is where it always was.
- Taking is atomic (`set -o noclobber`), and writes `<who>` in the first line and the start time in the second. `<who>` is the task and the kind of session, e.g. `dev 5.3`, given again to `release`, because each command runs in a new shell.
- Not free in time: exit 1 and the content of the file. It polls every 10 s.
- Compile before taking it (`make nano-tests`), so that the board isn't held meanwhile.
- `release` with no lock there: exit 0 and a message.

## 3. Skills and agreement

- `dev/SKILL.md`, `test/SKILL.md`: `TEST.lock` is taken and released only with the script; the rule against removing someone else's lock stays. `test` builds inside `make test-all`, so there it holds the lock for the whole run, as today.
- `dev/SKILL.md`, `devplan/SKILL.md`: the first line of `DEV.lock` is `Tasks: 6.5a 6.5b` (or `Tasks: none` for an instruction), the second the start time. 6.9c reads it.
- `planning/SKILL.md`: a new or changed row gets its `Needs`, and `Andre` only when a session can't do it alone; it is what lets the queue start it. The same line in `design/SKILL.md`, for the tasks it adds.
- `dev/queue.sh`: in the prompt of `resolve_deps`, "its row in TASKS.md" also names the column `Needs`. Nothing else.
- `WORKING_AGREEMENT.md` "Parallel sessions and locks": `TEST.lock` through the script. The plans that say "hold `TEST.lock`" (`ddc`, `eth`, `eth-video`, `usb-host`) can stay: the skill says how.

## Tests

By hand, for the script, with a temporary worktree (`git worktree add --detach <scratchpad>/lock-test`):
- taken in one folder, `take` in the other fails at once, and with MINUTES waits and succeeds after a release;
- two `take` at the same moment, 50 times: always exactly one wins;
- `release` by another `<who>` is refused; `show` in both folders says the same.

Then remove the worktree. For the column: a throwaway script that checks that every row has six cells and that each number in `Needs` exists in `TASKS.md` or `TASKS_DONE.md`.

`doc/`: nothing (it is about how we work, not about the system).
