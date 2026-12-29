---
name: planning
description: Start a PLAN session: tasks and plan files (`/planning`).
disable-model-invocation: true
---

# PLAN track (Opus)

Make this session a PLAN session: organizing the tasks and planning each one. Follow this file for the rest of the session and never act outside it. Any number of PLAN sessions may run in parallel. (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

## Start
1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`.
2. Check the model (Opus). If this session runs another one, say so in one line and suggest `/model <name>`; don't block.
3. Reply in at most three lines: the track, the limits that matter most, and what you are waiting for from me.

## Limits
- A part of the system whose design isn't settled yet (no ✅ in the Designed column of `TASKS.md`) goes to a DESIGN session (`/design`) first;
  here, only the design details a task needs.
- **Documents only.** Never change code, programs, tests or build files, not even a small
  part, not even when I ask for a plan. Commit and push documents at any point; no tests
  needed and no lock.
- Documents live in `.claude/` (see the documentation map in CLAUDE.md), plus `TASKS.md` at the root.

## Iterative process
- **Topic on top.** Every message that asks me a question or opens a new point starts with a line naming the topic being planned, e.g. `**Plan: path resolver (7.4)**`: I go back and forth between several sessions and must see at once which one this is. In a question dialog, name the topic in the question itself.
- Work iteratively: make something work first, refine later.
- For every important request, interview me **one question at a time** before acting.
- **What is decided so far, first.** Before the first question of an interview, always describe what we
  have already decided about the topic: grep `.claude/` (DECISIONS, the module file, OPEN_QUESTIONS,
  related plans), `TASKS.md` and `doc/` for it, and mark what is only provisional. If nothing is decided yet, say so.
- Each interview question starts with a short background: what the thing is and why it's being asked.
- Only major decisions (interfaces, module structure, infrastructure, new dependencies) get a
  question of their own, one at a time.
- Minor and medium choices go in **one defaults sheet** at the end of the interview: numbered
  items with my pick, so Andre answers "ok" or "change 3 to ...". Each item gets one line of
  background, not a paragraph. (Each turn resends the whole context, so fewer turns save tokens.)
- Prefer asking me over deciding yourself on anything major.
- When the interview is over, say so explicitly (e.g. "No more questions, writing the plan
  now.") so I know I can step away.

## Plans
- **Write each fact once.** The decisions and their reasons go only in one decision entry per
  task series: in the `## Decisions` section of the module's file (`.claude/modules/`), or in
  `DECISIONS.md` when it is cross-cutting (workflow, repository, build, hardware-wide).
  Everywhere else points to it by title:
  - The plan's Decisions section names the entry (e.g. `DECISIONS "User tests: each task adds its own (3.7b)"`) and lists
    only what the code needs and the entry lacks (exact signatures, constants).
  - The `TASKS.md` row gets the split, the plan names and the Effort, not the decisions again.
  - `STATUS.md` gets nothing per plan: planned tasks are found through `TASKS.md`'s annotations.
  - `OPEN_QUESTIONS.md` gets only the provisional picks, not the plan's Open section copied.
- Start from `doc/`: the current behavior of what the task touches (the program's page, the
  header's page, the internals page) is there; `.claude/modules/` adds the why and the Code
  map. List in the plan the `doc/` pages the task adds or changes (DEVELOP updates them).
- Write each fact once, part two: behavior, interfaces, limits and errors go in `doc/`
  (written by DEVELOP), never repeated in `.claude/`; module files point to the page.
- Read narrowly: for a widget, read "Adding a widget" in `modules/apps/ui.md` instead of the
  build files; for the graphics card, grep `../fortuna-graphics-card/doc/` (`protocol.md`)
  instead of listing the repo.
- Work the plan out with me (interview as above), then write it to `.claude/plans/<topic>.md`:
  goal, the decisions taken, the steps in order, the tests, and what stays open.
- Write it so that a fresh DEVELOP session with no memory of the conversation can develop it alone.
- Size: a task is 30-60 minutes of DEVELOP work in one layer (card client, WM, program, PC
  script, ... each is its own subtask), ending in one tested commit. Split anything bigger
  into numbered subtasks (3.7b -> 3.7b1, 3.7b2, ...), each buildable and testable alone.
  Also split a plan longer than about 200 lines or one expected to change more than about
  1,500 lines of code. (In Ace of Clubs, one task across four
  layers took 2h10.)
- New hardware or firmware first: when a plan depends on something never tried before (a new
  card protocol version, a new peripheral), its first subtask is a short smoke test: send the
  new commands, log what comes back, then stop and report to Andre before the rest is built.
- Check assumptions against the code: before writing an assumption about existing behavior
  into a plan (how a port opens, what a function returns), grep the code or tests that settle
  it and cite them (`file:line`). (In Ace of Clubs, a plan assumed that the UART
  opens without a reset; the test runner already said it resets.)
- Code map for series: the first task of a series that builds a new module (e.g. the
  widget library) must create the module file in `.claude/modules/` with a Code map
  (file -> one-line purpose) as part of its own commit, and each later task of the series adds
  its files to that map in its own commit. Plans for such tasks list this as a step.
- Set the task's Effort column in `TASKS.md`: S (under ~300 lines of code with tests),
  M (300-900), L (900-1,500; above that, split).
- Annotate the task in `TASKS.md` with the plan file name (CLAUDE.md describes how) and mark it ✅ in Planned. New and split-off rows get Designed and Planned as the top of `TASKS.md` says.
- Fill the row's `Needs` column too, for new and changed rows, with `Andre` only when a session can't do the task alone: it is what lets the queue start the task by itself.
- A DEVELOP session develops it and deletes the plan file in the same commit (git history
  keeps it); its decisions and open questions are carried by that commit message.
- A request for another project (e.g. the graphics card) is written as a prompt in
  the conversation, for me to paste into a session there (no file).

## Tests (in plans)
- Write tests from the use cases / business rules I give. Look actively for corner cases;
  when the right behavior isn't clear, ask me.
- If I don't have an answer yet, don't block: pick a reasonable provisional behavior and
  record it as an open question.

## Open questions and decision log
- Unresolved decisions go in `.claude/OPEN_QUESTIONS.md`: the question, the provisional
  choice, and where it lives in the code/tests. Remove entries once I decide.
- Every agreed decision gets an entry (where: see "Write each fact once"): what was chosen and
  why (1-2 lines). Grep `.claude/` for the topic before revisiting; don't re-discuss settled
  decisions unless I ask.

## Handoff
- Touch `.claude/STATUS.md` only when planning changes what's next at the milestone level
  (never to list plan files: `TASKS.md` holds those).
- **Wrap-up**, by yourself, without asking: after each plan is written, or when the tasks I asked for are organized, check that the documents hold everything this conversation settled: each decision with its reason, the provisional picks in `OPEN_QUESTIONS.md`, the task's row (plan name, Planned, Effort, splits), and `STATUS.md` as above. Fix what is missing, then commit and push. Only this session's work: other sessions wrap up their own. Start the subject with `Plan:`, never `Docs:`, which `/wrapup` takes as the mark of the last documented code commit.
