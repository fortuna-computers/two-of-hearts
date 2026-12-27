# Unattended dev queue: how to use it

Leave a list of DEVELOP items running overnight. `.claude/skills/dev/queue.sh` runs each item in its own
interactive Claude session (`claude --remote-control "/dev --unattended <item>"`, in its own tmux window), so every item starts with a fresh
context. An item that needs you is skipped, and the queue moves on. When the 5-hour usage limit is hit,
the queue waits for the reset and continues. Why it works this way: DECISIONS "Unattended dev queue".
The rules each session follows: the Unattended section of `.claude/skills/dev/SKILL.md`.

## Before starting

- No `.claude/DEV.lock`, and a clean working tree (`git status`): the script refuses otherwise.
- Every task-number item has a plan file annotated in `TASKS.md`, or is marked ✅ in both Designed and
  Planned there because it needs none (other items are skipped).
- Anything outside the repo that a plan's "Needs" lists (e.g. graphics card firmware) is done, and that
  is written in the plan, `STATUS.md` or `TASKS.md`. Nobody will be asked, so an unconfirmed need is a skip.
- The items are in `.claude/NEXT.txt` (see Start). Dependencies are added and ordered for you at start
  (below), but check what it added. An item that builds on a skipped one is skipped too.
- Leave the board connected and free (no TEST session running): items wait at most 30 minutes for `TEST.lock`.
- The driver doesn't touch the board, unless started with `--board`. That option doesn't work in this project yet: it needs
  `make board-test-off` and `make reset` in `kernel/`, and refuses to start without them. With it, before each item the driver checks the board (`make board-test-off`, which needs kshell to answer over the
  debug USB port, and leaves test mode off). If it doesn't answer, the driver resets it (`make reset`) and
  checks again; if it still doesn't answer, the **queue stops** (report entry `## Queue stopped`, Slack and push
  messages) and the remaining items stay in `NEXT.txt`. A `TEST.lock` left by the last item's session is removed
  first; one held by another session skips the check.

## Start

Write the items in `.claude/NEXT.txt` (gitignored), one per line, with `/dev`'s syntax: a task number,
`+` for tasks that share one plan file, or an instruction (no quotes needed). Blank lines are ignored.
When `.claude/FAILURE.md` lists failing tests, the first line is always
`fix the failing tests in .claude/FAILURE.md` (failing tests come first; whoever writes the file,
Claude included, adds it without asking).

```
9.11
9.12a+9.12b
9.13 keep the old flag working too
fix the ping timeout in nc
```

- A task line may carry a **note** after the task number (or `+` group), separated by a space: the session
  gets it as your instruction for that item, on top of the plan (the note wins where they conflict). An
  instruction line needs no note; start it with a word, not a number, or it is read as a task and a note.

Then:

```
tmux new -s queue "$(git rev-parse --show-toplevel)/.claude/skills/dev/queue.sh"
```

Works from any folder of the repo (a relative `.claude/...` path from `kernel/` opens a window that
exits at once with `[exited]`). Already inside tmux (`tmux new` refuses to nest), use
`tmux new-window -n queue "$(git rev-parse --show-toplevel)/.claude/skills/dev/queue.sh"`.

- **Dependency check**: before starting, a short read-only Claude call (Sonnet) reads `TASKS.md` and the
  plans, inserts each listed task's missing (not yet done) dependencies right before the first item that
  needs them, and moves a listed dependency that comes too late. The driver rewrites `NEXT.txt`, prints the
  changes and the new queue, and starts after 60 seconds (Enter: now; Ctrl-c: abort). If it got something
  wrong, abort, fix `NEXT.txt` and start with `--no-deps`, which skips the check. Items added while the
  queue runs are not checked.
- The driver runs the first line. When that item ends (done, skipped or failed), it deletes that line and
  reads the file again for the next one. So you can **edit the file while the queue runs**: reorder, add or
  remove items. The running item is not affected; it is found and deleted by its text, wherever it moved.
  Don't change the running item's line itself, or it will run again. If your editor holds the file open,
  reload it before saving: the driver rewrites it after each item. The queue ends when the file is empty.
- Without `--model`, each item runs on the model recommended for it in `TASKS.md`'s Model column (Haiku,
  Sonnet or Opus). Instructions and tasks without a recommendation run on Sonnet, with a warning in the output.
- `--model <name>` overrides that for every item (e.g. `--model sonnet`, which
  uses less of the usage limit when the plans are detailed).
- Detach with `Ctrl-b d`; the queue keeps running. Reattach with `tmux attach -t queue`.

## Follow it

- Each session has Remote Control on, named `queue <n>: <item>`: it shows in the Claude app (claude.ai/code),
  where you can watch it. Don't type into it: the driver decides the item is over when the session writes
  its report entry and ends its turn, and then closes it.
- In tmux, each session runs in its own window (`q<n>`) next to the driver's: `Ctrl-b n` / `Ctrl-b p`.
- `.claude/queue-logs/driver.log`: one line per event (item start, commits, limit waits, stashes).
- `.claude/QUEUE_REPORT.md`: one entry per finished item.
- A Slack message (#claude, via `scripts/notify-slack.sh`) arrives per finished or skipped item, and a push notification when the queue ends. The webhook URL lives in `.claude/slack-webhook` (gitignored); create it on a new machine.

## In the morning

1. Read `.claude/QUEUE_REPORT.md`. Each item is `DONE <hash>` (with tests, decisions and open questions)
   or `SKIPPED: <reason>` (with the question for you, the options, and the stash name).
2. Done items are already committed and pushed to master.
3. For each skipped item, answer its question. Then either restore its partial work and continue in an
   interactive `/dev` session:
   ```
   git stash list                   # find "queue: <item> skipped"
   git stash pop stash@{N}
   ```
   or drop the stash (`git stash drop stash@{N}`) and rerun the item in the next queue.
4. A stash named `queue: leftover of <item>` means a session died mid-work: check it the same way.
5. Hand the tree to TEST (`/test`) for the full battery. Each done item has already made its `Docs:` commit; run `/wrapup` only for
   an item whose session died after its push.

## Stop it early

`tmux kill-session -t queue` (or `Ctrl-c` in its window). The script then leaves `.claude/DEV.lock` behind
and may leave a half-done item in the tree. Check `git status`, stash or discard the changes, and delete the
lock by hand. Delete `.claude/TEST.lock` too if a session was using the board.

## When something goes wrong

- **Every item fails at once**: `driver.log` holds the sessions' error output and the session id of each
  item; read that session's transcript (`~/.claude/projects/<project>/<id>.jsonl`), or watch the next item's
  window. Common causes are a startup dialog that waits for a key, or actions refused by the `auto`
  permission mode (allow them in `.claude/settings.json`).
- **The limit wait looks wrong**: `driver.log` shows how long it sleeps. If it can't read the reset time from
  the message, it retries every 20 minutes, which is harmless: a refused call uses no tokens. The driver reads the limit
  from the session's transcript (the last entry is an API error with `"error":"rate_limit"`).
- **Network or overload errors**, or a session window that closed by itself: retried 3 times, 5 minutes
  apart (resuming the same session), then the item is marked FAILED. An item still running after 4 hours
  is marked FAILED.
- **An item that never writes its report entry**: 10 minutes after its turn ended, the driver types a reminder
  into the session (finish what still runs, then write the entry). If that turn also ends without one, the
  item is taken as ended 10 minutes later and the driver writes an `ENDED` entry naming the session.
- **Background work is refused.** A PreToolUse hook (`.claude/skills/dev/queue-guard.py`) refuses background
  Bash commands and agents, `Monitor` and `ScheduleWakeup` in queue sessions, so a session never ends its turn
  while its work runs (on 2026-12-18 the driver closed a session waiting on a background battery run and killed
  the run). Foreground Bash calls may last up to an hour (`BASH_MAX_TIMEOUT_MS`).
- **Never edit `queue.sh` while a queue runs**: bash reads a script as it goes, so the running driver
  would execute the edited text from the middle.
- **Do a trial run first** after changing the script: one small instruction item in `NEXT.txt`, e.g.
  `add a comment to kernel/main/main.c saying hello`, then revert its commit.
