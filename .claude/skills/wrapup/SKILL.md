---
name: wrapup
description: Update Claude's project docs (STATUS, TASKS.md, decisions, OPEN_QUESTIONS, module files, COVERAGE) from the latest code commits, then commit and push them as a "Docs:" commit.
disable-model-invocation: true
model: sonnet
---

DEVELOP and DEVPLAN sessions follow this file by themselves when their work is pushed, for the commits of that session only: they skip step 1's search and use what they still have in context, including my answers in the conversation. DESIGN and PLAN sessions have their own shorter wrap-up, in their skills.

By hand (`/wrapup`), for what a session left undone, such as one that died. Arguments (optional): a commit or range to document. Default: every commit after the last one whose subject starts with `Docs:`; leave out those whose decisions are already in the documents.

1. **Find what to document.** `git log --oneline -15`, pick the commits, then for each read `git show --stat --format=%B <c>`. The message body's `Decisions:` and `Open questions:` sections are the source for those docs. Look at diffs only where needed (`git show <c> -- '*.h' 'test/board/*'`), not whole diffs.
2. **Update, touching only what changed** (grep the big files, don't read them whole; edit in place):
   - `.claude/STATUS.md`: what's done, what's next.
   - `TASKS.md`: when a task is implemented, delete its row and add it to `.claude/TASKS_DONE.md` under the same section heading, automatically and without asking; when a section has no open rows left, remove its whole table from `TASKS.md`. Also sweep all of `TASKS.md` (not only this run's commits) for rows whose parts are all done (marked "done" or with done commits in `git log`) and move them; for a row with some parts done, keep the row and add the done parts to `.claude/TASKS_DONE.md`. Never renumber tasks.
   - Decisions: one entry per decision from the commit message (what and why, 1–2 lines), in the `## Decisions` section of the module's file, or in `.claude/DECISIONS.md` if it is cross-cutting (workflow, repository, build, hardware-wide).
   - `.claude/OPEN_QUESTIONS.md`: add the new ones (question, provisional choice, where in code); remove those the commits settled.
   - `.claude/modules/**/<module>.md`: for each module whose design changed: the why and the Code map only. Behavior, interfaces, limits and errors are in `doc/` (DEVELOP's): link the page, don't copy it.
   - `.claude/COVERAGE.md`: if `test/board/` changed, or a hand check (its "Checks by hand" section) was added or done.
   - `.claude/design.md`: only if the module list or overall picture changed.
   - Never write `doc/`: DEVELOP keeps it in sync. If a commit left a `doc/` page out of date, add it to STATUS's "Next".
3. **If something is unclear** (a decision without a reason, a task you can't match), ask rather than invent.
4. **Commit and push** only the `.claude/` files and `TASKS.md`: subject `Docs: <task>`, plus the commit attribution lines. No test run needed.
5. Report in a few lines what was updated.
