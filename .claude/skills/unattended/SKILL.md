---
name: unattended
description: Show the unattended dev queue's current state: a table of the queued items and their status (`/unattended`). Prints once and quits.
disable-model-invocation: true
model: haiku
---

The queue of this skill, `queue.py`, was replaced by the queue runner on 2026-12-29 and no longer reads the tasks (`.claude/UNATTENDED_QUEUE.md`): say so in one line with the answer.

Read-only: this skill never edits files, commits, or touches the queue, its locks or the board. It belongs to no track.

1. Run `.claude/skills/dev/queue.py --status` (one Bash call, nothing else to read). It prints whether the queue runs, and a Markdown table of what runs, what ended in the last 24 hours, and what waits and for what (see `.claude/UNATTENDED_QUEUE.md`).
2. Shorten Description and Detail to a few words where they are long.
3. Reply with the table and the queue line only: no summary, no comment, no repeat.
