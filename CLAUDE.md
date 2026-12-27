# Two of Hearts

A homebrew computer, the second of the series named after playing cards and the successor of Ace of Clubs (`../ace-of-clubs`): a custom OS on FreeRTOS for the Waveshare ESP32-P4-Nano. The goals are in `.claude/design.md`.

## How we work

@.claude/WORKING_AGREEMENT.md

Project-specific notes on the agreement:
- The workflow is Ace of Clubs' own, carried over unchanged (Andre, 2026-12-22): same tracks, skills, locks and documents.
- Claude's documents live in `.claude/`; `TASKS.md` (the roadmap, shared with Andre) is at the repo root; `doc/` will be the human documentation.
- Plans and tasks: when a plan is finished for a task in `TASKS.md`, annotate that task with the name of the plan file (`.claude/plans/<topic>.md`). A DEVELOP session deletes the plan file when the task is developed (git history keeps it) and moves the task's row to `.claude/TASKS_DONE.md` in the same commit.
- Branching: commit and push straight to `master` for now.
- Sessions follow the tracks; start one with `/design`, `/planning`, `/dev`, `/devplan`, `/test` or `/doc` (each skill holds its track's rules).
- To look into a running emulator, use `scripts/pc-link.py` (`log`, `show`, `set`, `do`, `kshell`, `restart`; `--nano` for the board, `--dir` for its folder; `doc/user/pc-link.md`): the programs go on, and a crash comes with the functions' names.
- The skills, `UNATTENDED_QUEUE.md` and `DOCUMENTATION.md` still name Ace's tools (`make board-test`, `kshell-drive.sh`, `testmode`, `screenshot.py`) and cite Ace's DECISIONS entries and task numbers. Those tools don't exist here yet. The task that builds a replacement updates the texts that name it.

## Ace of Clubs as a reference

`../ace-of-clubs` is read-only from here: never change or commit in it. Its `doc/` says how things behave and its `.claude/` why (DECISIONS, module files). Grep it for a topic before designing the same thing again. Its decisions don't bind this project.

## Documentation map

- `TASKS.md` (repo root): the roadmap, open tasks only; `.claude/TASKS_DONE.md` the done ones, by section. Never renumber tasks.
- `.claude/STATUS.md`: what's done and what's next. Read it at session start.
- `.claude/design.md`: goals, hardware facts, overall design and the module index.
- `.claude/pinout.md`: every header pin and what uses it; the other parts needed and their pins.
- `.claude/DECISIONS.md`: settled cross-cutting decisions (what and why, bold title). A module's own go in the `## Decisions` section of its module file. Check before reopening a topic.
- `.claude/modules/kernel/*.md`, `.claude/modules/apps/*.md`: one file per module: details, Code map, decisions, open design questions.
- `.claude/OPEN_QUESTIONS.md`: provisional choices made in code/tests.
- `.claude/FAILURE.md`: the last full battery run (written by TEST).
- `.claude/DOCUMENTATION.md`: the standard for `doc/`. `doc/` is the single source of truth for what the system does; `.claude/` holds only the why, plans and status.

To save tokens: at session start read only `.claude/STATUS.md`. Grep the other files for the topic at hand; read only the module files the task needs. Ask before adding any new tool or dependency.
