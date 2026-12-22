---
name: unattended
description: Show the unattended dev queue's current state: a table of the queued items and their status (`/unattended`). Prints once and quits.
disable-model-invocation: true
model: haiku
---

Read-only: this skill never edits files, commits, or touches the queue, its locks or the board. It belongs to no track.

1. Run `.claude/skills/unattended/status.sh` (one Bash call, nothing else to read). It prints the queue's state and a Markdown table built from `.claude/queue-logs/driver.log`, `.claude/QUEUE_REPORT.md` and `.claude/NEXT.txt` (see `.claude/UNATTENDED_QUEUE.md`).
2. Fill the Description column from the matching row in `TASKS.md` (grep the item number, e.g. `grep -n '18.2.3' TASKS.md`), in a few words. If the script's description just repeats the item number, replace it with that short text. Shorten Detail to a few words too.
3. Reply with the table and the queue line only: no summary, no comment, no repeat.
