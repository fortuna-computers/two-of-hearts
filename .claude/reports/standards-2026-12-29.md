# Our standards in Two of Hearts

Skipped: four rules of the project contradict the standards.

Versions: from none to 8a372aee6c11427e49af9e6b814939f4171037b2. Nothing was changed, committed or pushed.

## The question

Four rules can't be followed together with the standards. The quotes and the exact text to change are in the question of this answer.

1. **What TEST commits**: everything in the tree (project) or only `FAILURE.md` (standards). Options: ours (my pick), or the project's.
2. **How document sessions add files**: whole folders (project) or each file by name (standards). Options: ours (my pick), or the project's.
3. **Task numbers**: they never change (project), but numbers with letters are refused by the task files (standards). Options: ours, numbered in order; or in between, each letter becomes its place in the alphabet, 7.14d is 7.14.4 (my pick). The project's isn't possible, because the queue runner can't read those numbers.
4. **Top folders of `doc/`**: three (project) or two (standards). Options: ours, or the project's (my pick).

## What is already clear about the rest

- **The skills and the working agreement** come from the same origin as ours, so most of the text is the same. The project's own rules would be joined to ours: the board's lock (`TEST.lock`, `scripts/board-lock.sh`), putting back the settings changed on the board, which board tests to run and when, Ace of Clubs as a reference, and `COVERAGE.md` in the wrap-up.
- **`scripts/notify-slack.sh`** is already identical to ours.
- **`.claude/DOCUMENTATION.md`** would keep the project's templates (headers, shell programs, applications) and its rules on examples, the Help application and the diagrams. Our templates for web calls and frontend screens would be left out.
- **The tests**: `make test` and `make test-all` have the same names here.
- **The tasks**: `TASKS.md` has 77 open tasks and `.claude/TASKS_DONE.md` has 162 done. They would go to `.claude/tasks.yaml` and `.claude/tasks_done.yaml`. The Effort column has no field there, so it would go in each task's document. The plans, now named by topic, would be named by number.
- **The project's own queue is replaced by the queue runner.** `.claude/skills/dev/queue.py` reads `TASKS.md`, so it stops working when that file goes. `NEXT.txt`, `QUEUE_REPORT.md` and `.claude/UNATTENDED_QUEUE.md` go with it, and so does the `/unattended` skill. An unattended session would also no longer skip a task after about 45 minutes: the queue runner watches the time. I may not touch code, so `queue.py`, `queue-guard.py` and `test_queue.py` would stay until you delete them.

## To look at

- Stop the project's own queue before you start this again, if it is running. I didn't check whether it is.
- DECISIONS says that the queue always runs on the Raspberry Pi, for the board, and with two sessions at once because three ran out of memory. The queue runner needs the same settings.

## Blocked actions

None.
