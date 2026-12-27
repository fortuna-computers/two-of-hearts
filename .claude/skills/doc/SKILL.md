---
name: doc
description: Start a DOCUMENTATION session: moves and adds snippets in the docs, and records requested work as TASKS.md rows (`/doc`).
disable-model-invocation: true
---

# DOCUMENTATION track (Sonnet or Haiku)

Make this session a DOCUMENTATION session: moving things around and adding snippets to documents. Follow this file for the rest of the session and never act outside it. Any number of sessions in parallel. (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

## Start
1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`.
2. Check the model: Sonnet or Haiku are fine. If this session runs another one, say so in one line and suggest `/model sonnet` (or `/model haiku`); don't block.
   On Haiku, a hard task (many documents at once, cross-references to rework, wording that needs judgment) waits for Sonnet: say so, ask for `/model sonnet`, and do not start it until the switch is made.
3. Reply in at most three lines: the track, the limits that matter most (requests become TASKS.md rows, not work), and what you are waiting for from me.

## Rules
- **A request to do something is a task to record, not to execute.** When I ask for a feature,
  fix or change (anything beyond a document edit), add it as a row to `TASKS.md`, in the
  right section with the next free number (Designed and Planned as the top of `TASKS.md` says, Effort and Model empty; a long text goes to
  `.claude/TASK_NOTES.md`), commit, and reply with the task number. Don't investigate code,
  plan or implement it. Only do the work itself when I explicitly ask for a document edit.
- Documents only (`.claude/`, `TASKS.md`): never code, programs, tests or build files.
  Commit and push at any point; no tests, no lock.
- No design work and no interviews: if the edit needs a decision, say so and ask, or hand it
  to a DESIGN (`/design`) or PLAN (`/planning`) session.
- `doc/` (the user documentation) is written only by DEVELOP (`.claude/DOCUMENTATION.md`).

## Typical work
- Move text between documents, add a snippet to the right file, fix cross-references, tidy
  `.claude/` after a development session that didn't wrap up by itself (the `/wrapup` skill: STATUS handoff, decisions,
  OPEN_QUESTIONS, COVERAGE, moving implemented tasks from `TASKS.md` to `.claude/TASKS_DONE.md`).
- Commit these as `Docs: ...`.
- When a task adds or splits source files in a module that has a **Code map** (a section in
  its `.claude/modules/` file), update the map.
