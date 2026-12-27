# The queue that runs several sessions (6.9c)

Goal: `.claude/skills/dev/queue.py` replaces `queue.sh`. It runs until stopped, picks up by itself every task that is ready, and develops up to three at once, each in a worktree.

Decisions: DECISIONS "Parallel developments (6.9)". Needs 6.9a (the column `Needs`, `board-lock.sh`, the form of `DEV.lock`) and 6.9b.

## What is left

The queue, its tests, the skills and the documents are done (f043e97, 18c14f9). Left is the last line of "Tests", on the Raspberry Pi, where the queue always runs (DECISIONS). With Andre there:

1. `python3 .claude/skills/dev/test_queue.py`: it was only run on the PC. It needs tmux, pgrep and Python 3.10.
2. `echo 2 > .claude/queue-max`, and two small tasks in `NEXT.txt`, with Andre's OK on which (on 2026-12-27 he agreed to 6.5a and 3.2a). Start the queue as `UNATTENDED_QUEUE.md` says. When both run, `echo 0 > .claude/queue-max`, so that nothing else starts.
3. Look at what 6.9b saw only on the PC: whether a dialog about trusting the folders appears, and how long `make test` takes in two folders at once. Also whether the Claude app shows the names `queue 1: ...` and `queue 2: ...`.
4. At the end: delete `queue-max` and this plan, and move 6.9c to `TASKS_DONE.md`.

## Found by the trial

The trial's answers (2026-12-27):

- No dialog about trusting the folders appeared, although only the main folder was accepted before.
- The Stop hook and `queue-guard.py` ran, and the marker appeared in the main folder.
- The transcripts are where expected: `~/.claude/projects/` with the worktree's path, `/` replaced by `-`.
- The mode `auto` lets a session write in the main folder's `.claude/queue-logs/`.
- `make test` in both worktrees at once passed, all 67: 42 s and 47 s with the whole build, 21 s without.
- The memory tools showed this project's memories in one session; in the other the memory server couldn't be reached. An unattended session must not depend on them.
- Commit and `git pull --rebase` worked in the worktree with nothing refused: `queue-1` tracks `origin/master`, which had nothing new, so no real rebase was tried. `git pull` warns that `origin` redirects to `github.com/fortuna-computers/two-of-hearts.git`.

## What stays from `queue.sh`

Carry these over, with their reasons, which are in its comments: interactive sessions in tmux windows with Remote Control; the Stop hook and its marker; `queue-guard.py`; reading the usage limit and other errors from the transcript's tail (`api_error`); the reminder to a session that ended without a report; 3 retries 5 minutes apart; 4 hours per item; the model from the column `Model` (`item_model`); `--model`. Dropped: `resolve_deps` (the column replaces it), `--no-deps`, `--board` with `board_check` (it never worked here), `DEV.lock`, the check for a clean main folder, and the push at the end.

## Files

In the main folder's `.claude/`, all in `.gitignore`:

| File | What |
|---|---|
| `NEXT.txt` | as today: lines that Andre adds, with notes. May be missing or empty |
| `queue-max` | how many at once. Missing: 3. `0`: start nothing new. Read before each start. More than 3 is allowed: a slot per session |
| `queue-running` | one line per session that runs: `<slot> <item>`. Written by the queue |
| `queue-tried.json` | item -> hash of what it was started from (below) |
| `QUEUE_REPORT.md` | as today, written only by the queue. It goes on between runs |
| `queue-logs/<n>.report` | the entry of one session, which the queue copies to the report |

The queue holds a `flock` on `queue-running` while it lives, so a second one refuses to start.

It never reads or changes the main folder's working tree, except for these files and `DEV.lock`. `TASKS.md`, `TASKS_DONE.md`, `FAILURE.md` and the plans are read from `origin/master` (`git fetch`, then `git show origin/master:TASKS.md`).

## What to start next

Every 15 s, if fewer than `queue-max` run and no usage limit is being waited for, take the first item that can start, in this order:

1. `FAILURE.md` doesn't start with "All green": the item `fix the failing tests in .claude/FAILURE.md`. While it waits or runs, nothing else starts.
2. The lines of `NEXT.txt`, from the top.
3. The rows of `TASKS.md`, from the top, with ✅ in Designed and Planned.

An item that can't start is passed over, never waited for. A task can start when:
- everything in its `Needs` is done, by the rule in `TASKS.md`. A word that isn't a task number is never done, except `Andre` for a line of `NEXT.txt`: writing it there is his OK;
- it isn't running, nor in the first line of `DEV.lock`;
- it wasn't tried yet with the same row and plan: `queue-tried.json` has the hash of both (for the failing tests, of `FAILURE.md`). It is written at the start of the item, whatever its end, so that nothing can run in a loop. A line of `NEXT.txt` ignores this.

A line of `NEXT.txt` that isn't ✅ in both columns, or whose task doesn't exist, is reported once in the log and on Slack, and stays. A `+` group needs what its tasks need, less each other. An instruction can always start. The line is deleted when its item ends, found by its text.

When nothing runs and nothing can start: one Slack message, with what is waiting and for what. Again only after something ran.

This part is pure functions over the texts of the files, with no git and no clock: `is_done(task, open, done)`, `ready(...)`, `next_item(...)`.

## A slot

`../two-of-hearts-queue-<n>`, `n` from 1, made when first needed. Beside the main folder, so that `../ace-of-clubs` and `../fortuna-graphics-card` are found from it.

Before an item: `git fetch`, `git switch -C queue-<n> origin/master`, `git clean -fd` (without `-x`: `build/` stays). `.claude/slack-webhook` is a link to the main folder's.

After an item, whatever its end:
- if the tree has changes or `HEAD` isn't in `origin/master`: commit all of it on the branch `skipped/<task>` (`-2`, `-3` if it exists; for an instruction, its first words), local, never pushed, and name it in the report. The session itself saves nothing;
- `board-lock.sh release` if the lock's first line is this item's.

The same check runs on every slot when the queue starts, for what a killed queue left.

## A session

- Environment: `QUEUE_MARKER` as today, and `QUEUE_REPORT_ENTRY`, the path of its `<n>.report`. It has ended when the marker is there and that file isn't empty.
- A usage limit stops all of them at about the same time. Each session waits for the reset and is resumed; until then nothing new starts.
- Ctrl-C: closes the sessions, saves the slots as above, and takes their items out of `queue-tried.json`, so that the next run starts them again.

## Skills and documents

- `dev/SKILL.md`, "Unattended":
  - it works in the folder where it was started and never touches the main one, except for `TEST.lock` through the script;
  - pull with `git pull --rebase`, push with `git push origin HEAD:master`; a refused push means pull again;
  - **a conflict**: resolve it, keeping both changes, run `make test` again, and say in the report which files had one. If the two changes contradict each other, skip;
  - if the pull brought other code (anything outside `.claude/`, `doc/` and `TASKS.md`), `make test` again before the push, also without a conflict;
  - the board: `board-lock.sh take "<who>" 55`, up to twice more while it isn't free (a command lasts at most an hour; about 2 hours in all), then skip. `<who>` is `queue <item>`;
  - a skip leaves the tree as it is; no stash. The report goes to `$QUEUE_REPORT_ENTRY`. The rule about items that depend on a skipped one goes: the queue does it.
- `dev/SKILL.md`, `devplan/SKILL.md`, with Andre there: before taking `DEV.lock`, refuse a task that is in `.claude/queue-running`.
- `WORKING_AGREEMENT.md`: development with Andre is one at a time in the main folder, with `DEV.lock`; unattended ones run beside it in worktrees. "If it conflicts, stop and tell me" stays for sessions with him.
- `UNATTENDED_QUEUE.md`: rewritten, shorter. `CLAUDE.md`: its line on parallel work, if any is wrong by then.
- `queue.py --status` prints the table for `/unattended`, and `status.sh` goes. It shows what runs, what ended in the last 24 hours, and what waits and for what.
- `queue.sh` is deleted.

## Tests

`.claude/skills/dev/test_queue.py`, with `unittest`, run by hand when the queue changes (in the comment at the top of `queue.py`):
- `is_done`: a task done; open; split with some parts done; split with all done; `7.5` against `7.50`; one that exists nowhere (not done, and in the log).
- What starts: order of the three sources; an item passed over for the next; `Andre` in `TASKS.md` and in `NEXT.txt`; another word; a running task and those that need it; `DEV.lock`; tried and unchanged, tried and with a new plan; failing tests hold all the rest; `queue-max` 0; a `+` group; a note.
- The whole queue, on a temporary repository with a bare `origin`, and a false `claude` (from the environment variable `QUEUE_CLAUDE`) that does what the item's note says: finish, skip with changes, end without a report, die, push with a conflict. Checks the slots, the branches, the report and what started when. Short times from the environment. In tmux with a server of its own (`tmux -L`).

Then for real: with `queue-max` 2 and Andre's OK on which tasks, two small ones at once.

## Open

- Running the full battery by itself after some tasks: not now. `/test` stays Andre's to start.
