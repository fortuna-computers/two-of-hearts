# Two of Hearts

A homebrew computer, the second of the series named after playing cards and the successor of Ace of Clubs (`../ace-of-clubs`): a custom OS on FreeRTOS for the Waveshare ESP32-P4-Nano. The goals are in `.claude/design.md`.

## How we work

@.claude/WORKING_AGREEMENT.md

Project-specific notes on the agreement:
- The workflow came from Ace of Clubs (Andre, 2026-12-22): same tracks, skills, locks and documents. Since 2026-12-29 it follows the standards that Andre's projects share; the version is in `.claude/standards-version`.
- Claude's documents live in `.claude/`, with the roadmap, `.claude/tasks.yaml`, which is shared with Andre; `doc/` is the human documentation.
- Plans and tasks: a task's files are found by its number: the plan in `.claude/plans/7.9.2.md`, and what the user wants, when the title isn't enough, in `.claude/tasks/7.9.2.md`. The session that writes the plan sets `planned: true`. A DEVELOP session deletes both files when the task is developed (git history keeps them) and moves the task to `.claude/tasks_done.yaml` in the same commit.
- Branching: commit and push straight to `master` for now.
- Sessions follow the tracks; start one with `/design`, `/planning`, `/dev`, `/devplan`, `/test` or `/doc` (each skill holds its track's rules).
- `/audit` shows what the system uses (flash, SRAM, PSRAM, testing time) against its limits. A new limit gets a line in `.claude/skills/audit/audit.py`.
- The board: while `.claude/TEST.lock` is held, whatever uses the board refuses everyone but the holder. After `scripts/board-lock.sh take "dev 5.3"`, start each such command with the same words: `BOARD_OWNER="dev 5.3" make nano-test` (also `make test-all`, `make nano-flash`, `scripts/pc-link.py --nano`). Never use the words of another session. Only when Andre will use the board by hand, `take --now "dev 5.3"` takes it from a session of the queue at once.
- To look into a running emulator, use `scripts/pc-link.py` (`log`, `show`, `set`, `do`, `kshell`, `restart`; `--nano` for the board, `--dir` for its folder; `doc/user/pc-link.md`): the programs go on, and a crash comes with the functions' names.

## Ace of Clubs as a reference

`../ace-of-clubs` is read-only from here: never change or commit in it. Its `doc/` says how things behave and its `.claude/` why (DECISIONS, module files). Grep it for a topic before designing the same thing again. Its decisions don't bind this project.

## Documentation map

- `.claude/tasks.yaml`: the roadmap, open tasks only, with its fields explained at the top; `.claude/tasks_done.yaml` the done ones, with what was built in `.claude/tasks/<number>.md` for those before 2026-12-30. Renumber tasks only in a reorder that Andre asks for, with every reference. When the standards came (2026-12-29), each letter of a task number became its place in the alphabet, once: 7.14d is 7.14.4, 3.5c2 is 3.5.3.2. Old numbers in code and commits are read that way.
- `.claude/STATUS.md`: what's done and what's next. Read it at session start.
- `.claude/design.md`: goals, hardware facts, overall design and the module index.
- `.claude/pinout.md`: every header pin and what uses it; the other parts needed and their pins.
- `.claude/DECISIONS.md`: settled cross-cutting decisions (what and why, bold title). A module's own go in the `## Decisions` section of its module file. Check before reopening a topic.
- `.claude/modules/kernel/*.md`, `.claude/modules/apps/*.md`: one file per module: details, Code map, decisions, open design questions.
- `.claude/OPEN_QUESTIONS.md`: provisional choices made in code/tests.
- `.claude/FAILURE.md`: the last full battery run (written by TEST).
- `.claude/DOCUMENTATION.md`: the standard for `doc/`. `doc/` is the single source of truth for what the system does; `.claude/` holds only the why, plans and status.

To save tokens: at session start read only `.claude/STATUS.md`. Grep the other files for the topic at hand; read only the module files the task needs. Ask before adding any new tool or dependency.
