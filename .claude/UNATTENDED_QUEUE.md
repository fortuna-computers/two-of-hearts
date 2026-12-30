# Unattended dev queue: how to use it

**Replaced on 2026-12-29 by the queue runner.** `queue.py` reads `TASKS.md`, which is gone (the tasks are in
`.claude/tasks.yaml`), so it no longer works. This page describes it as it was, with the old task numbers.

`.claude/skills/dev/queue.py` develops by itself every task that is ready, up to three at once, until you
stop it. Each item gets its own interactive Claude session (`/dev --unattended <item>`), with a fresh context,
in its own tmux window and its own git worktree (`../two-of-hearts-queue-1`, `-2`, ...). So you can go on
working in the main folder meanwhile. An item that needs you is skipped. When the usage limit is hit, the
queue waits for the reset and continues. Why it works this way: DECISIONS "Parallel developments (6.9)".
The rules each session follows: the Unattended section of `.claude/skills/dev/SKILL.md`.

**Run it on the Raspberry Pi**, the computer that the Nano is connected to: many tasks need tests on the board.

## Start and stop

```
tmux new -s queue .claude/skills/dev/queue.py
```

- Already inside tmux: `tmux new-window -n queue .claude/skills/dev/queue.py`. Detach with `Ctrl-b d`;
  `tmux attach -t queue` comes back.
- `--model <name>` overrides, for every item, the column `Model` of `TASKS.md`. Without either: Sonnet.
- Stop it with `Ctrl-C` in its window. It closes its sessions, keeps their work in branches (below), and the
  next queue starts those items again. After a `kill -9` or a power cut the next queue does the same.
- Leave the board connected. Sessions take turns with it, and wait up to about 2 hours for it.

## What it starts

In this order, passing over what can't start:

1. When `.claude/FAILURE.md` lists failing tests: a session to fix them. Until it ends, nothing else starts.
2. The lines of `.claude/NEXT.txt`, from the top.
3. The tasks of `TASKS.md`, from the top, with ✅ in Designed and Planned and everything in `Needs` done.

It reads `TASKS.md`, `FAILURE.md` and the plans as pushed to `master`: push a new plan, and it can start within a
minute. A task that you are developing (`DEV.lock`) is left alone. A task runs once: if it was skipped, it
is tried again only when its row or its plan changes, or from `NEXT.txt`.

## `NEXT.txt`

For what should go first, what isn't a task, and what needs a note. One item per line; it may be missing.

```
9.11
9.12a+9.12b
9.13 keep the old flag working too
fix the ping timeout in nc
```

- `+` joins tasks that share a plan file. Text after the task is a **note**: your instruction for that item, which wins over the plan.
- Any other line is an instruction. Start it with a word, not a number.
- A task here still needs ✅ in both columns and what is in its `Needs`, except `Andre`: writing it here is
  your OK. A line that can't ever start is reported on Slack once, and stays.
- Edit the file at any time. A line is deleted when its item ends, so don't change the line of an item that runs.

## How many at once

Write a number in `.claude/queue-max`: `echo 1 > .claude/queue-max`. It counts from the next start on. Without the
file: 3. With `0` nothing new starts, and what runs goes on to its end.

## Follow it

- `/unattended`, or `.claude/skills/dev/queue.py --status`: what runs, what ended in the last 24 hours, and
  what waits and for what.
- Each session is in the Claude app (claude.ai/code), named `queue <n>: <item>`, and in the tmux window `q<n>`. Don't
  type into it: the queue closes it when it writes its report and ends its turn.
- Slack (#claude): a message per item, and one when nothing runs and nothing can start. It needs
  `.claude/slack-webhook` (gitignored) or `SLACK_WEBHOOK_URL`.
- `.claude/queue-logs/driver.log`: one line per event, with each session's id.

## Afterwards

1. Read `.claude/QUEUE_REPORT.md`: one entry per item, `DONE <hash>`, `SKIPPED: <reason>` with the question for
   you, `FAILED` or `ENDED`. The newest is last. Delete old entries when you like.
2. Done items are already pushed, with their `Docs:` commit.
3. The work of an item that didn't finish is in a local branch, `skipped/<task>`, named in the report. To go on with it, in a
   `/dev` session: `git merge --squash skipped/6.5a`. To throw it away: `git branch -D skipped/6.5a`. Then answer the
   question in the plan and push it: the queue starts the task again.
4. Run `/test`: the queue doesn't run the full battery.

## When something goes wrong

- **Every item fails at once**: `driver.log` has the sessions' error output. Read a session's transcript
  (`~/.claude/projects/<the worktree's path, with - for />/<id>.jsonl`), or watch its window. Common causes: a dialog
  at the start that waits for a key, or actions refused by the permission mode `auto`.
- **Usage limit**: read from the session's transcript, with the reset time. If the time can't be read, it tries
  again every 20 minutes, which costs nothing. Meanwhile nothing new starts.
- **Network errors, or a window that closed by itself**: the same session is resumed, 3 times, 5 minutes apart,
  then the item is FAILED. So is one that worked for 4 hours.
- **A session that ends its turn without a report**: after 10 minutes the queue reminds it, once; the second time the item is `ENDED`.
- **Background work is refused** (`queue-guard.py`), because a session whose turn has ended gets closed: on
  2026-12-18 that killed a battery run midway.
- **After changing `queue.py`**: run `python3 .claude/skills/dev/test_queue.py` (about 15 s, needs tmux), and start the queue again.
