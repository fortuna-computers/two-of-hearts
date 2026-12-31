---
name: planning
description: Start a PLAN session: tasks and plan files (`/planning`).
argument-hint: "[<what to plan> | --recheck <name> <numbers> -- removed: <number> <title>]"
disable-model-invocation: true
---

# PLAN track (Opus)

Make this session a PLAN session: organizing the tasks and planning each one. Follow this file for the rest of the session and never act outside it. Any number of PLAN sessions may run in parallel. (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

The arguments: `$ARGUMENTS`. If they start with `--recheck`, follow only the Unattended section at the end of this file, not "Start".

## Start
1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`.
2. Check the model (Opus). If this session runs another one, say so in one line and suggest `/model <name>`; don't block.
3. Reply in at most three lines: the track, the limits that matter most, and what you are waiting for from me.

## Limits
- A part of the system whose design isn't settled yet (no `designed` in `.claude/tasks.yaml`, on the task or a group above it) goes to a DESIGN session (`/design`) first;
  here, only the design details a task needs.
- **Documents only.** Never change code, programs, tests or build files, not even a small
  part, not even when I ask for a plan. Commit and push documents at any point; no tests
  needed and no lock.
- Documents live in `.claude/` (see the documentation map in CLAUDE.md).

## Iterative process
- **Topic on top.** Every message that asks me a question or opens a new point starts with a line naming the topic being planned, e.g. `**Plan: path resolver (7.4)**`: I go back and forth between several sessions and must see at once which one this is. In a question dialog, name the topic in the question itself.
- Work iteratively: make something work first, refine later.
- For every important request, interview me **one question at a time** before acting.
- **What is decided so far, first.** Before the first question of an interview, always describe what we
  have already decided about the topic: grep `.claude/` (DECISIONS, the module file, OPEN_QUESTIONS,
  related plans), `.claude/tasks.yaml` and `doc/` for it, and mark what is only provisional. If nothing is decided yet, say so.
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
  - The plan's Decisions section names the entry (e.g. `DECISIONS "User tests: each task adds its own (3.7.2)"`) and lists
    only what the code needs and the entry lacks (exact signatures, constants).
  - `.claude/tasks.yaml` gets the split and the marks, not the decisions again.
  - `STATUS.md` gets nothing per plan: planned tasks are found through `planned` in `.claude/tasks.yaml`.
  - `OPEN_QUESTIONS.md` gets only the provisional picks, not the plan's Open section copied.
- Start from `doc/`: the current behavior of what the task touches (the program's page, the
  header's page, the internals page) is there; `.claude/modules/` adds the why and the Code
  map. List in the plan the `doc/` pages the task adds or changes (DEVELOP updates them).
- Write each fact once, part two: behavior, interfaces, limits and errors go in `doc/`
  (written by DEVELOP), never repeated in `.claude/`; module files point to the page.
- Read narrowly: grep for the topic and open only the files the task touches, instead of listing the repo; for the graphics card, grep `../fortuna-graphics-card/doc/` (`protocol.md`).
- Work the plan out with me (interview as above), then write it to `.claude/plans/<number>.md`, one file per task:
  goal, the decisions taken, the steps in order, the tests, and what stays open.
- Write it so that a fresh DEVELOP session with no memory of the conversation can develop it alone.
- Size: a task is 30-60 minutes of DEVELOP work in one layer (kernel module, driver, program, PC
  script: each is its own subtask), ending in one tested commit. Split anything bigger
  into numbered subtasks (3.7 -> 3.7.1, 3.7.2, ...; 3.7 becomes a group and loses `planned`), each buildable and testable alone.
  Also split a plan longer than about 200 lines or one expected to change more than about
  1,500 lines of code. (In Ace of Clubs, one task across four
  layers took 2h10.)
- The unknown first: when a plan depends on something never tried before (a library, new
  hardware or firmware, a new peripheral), its first subtask is a short smoke test: try it, log what comes
  back, then stop and report to Andre before the rest is built.
- Check assumptions against the code: before writing an assumption about existing behavior
  into a plan (how a port opens, what a function returns), grep the code or tests that settle
  it and cite them (`file:line`). (In Ace of Clubs, a plan assumed that the UART
  opens without a reset; the test runner already said it resets.)
- Code map for series: the first task of a series that builds a new module must create the module file in `.claude/modules/` with a Code map
  (file -> one-line purpose) as part of its own commit, and each later task of the series adds
  its files to that map in its own commit. Plans for such tasks list this as a step.
- Sizes, to decide on a split: S (under ~300 lines of code with tests),
  M (300-900), L (900-1,500; above that, split). They aren't written in `.claude/tasks.yaml`.
- Set `planned: true` on the task in `.claude/tasks.yaml`, and its `model`. New and split-off tasks get their fields as the top of the file says.
- Set `conflicts_with` when the plan touches the same code as another open task, so much that the two developed at the same time would make too many git conflicts.
- Fill `needs` too, for new and changed tasks, and `needs_user` only when a session can't do the task alone (not for a check of mine at the end: see the next point): they are what lets a queue start the task by itself.
- **My check at the end**: when all that a task needs from me is to see or test the result, don't set `needs_user`. Give the plan a last section, `## For Andre, at the end`, with the steps and what I should see. The task is developed without me and then skipped, with its code in a branch, until I check it (`/dev`, "My check at the end"). `needs_user` stays for what is needed from me before or during the development.
- **A task that waits for my check** (`skipped` starts with `Implemented, waits for your check`) isn't resolved here: tell me to start `/dev <number>`, and leave the mark.
- **Resolving a skipped task**: when the task I name has `skipped`, start from its reason. Once I answer, write the answer in its plan, or in `.claude/tasks/<number>.md` when it has no plan, remove `skipped` (and `planned` or `designed`, if the answer undoes them), commit and push: the task is ready again.
- A DEVELOP session develops it and deletes the plan file in the same commit (git history
  keeps it); its decisions and open questions are carried by that commit message.
- A request for another project (e.g. the graphics card) is written as a prompt in
  the conversation, for me to paste into a session there (no file).

## Tests (in plans)
- A task that a user can see adds a user test in `test/user/` (`doc/internals/pc-tool.md` "User tests").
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
  (never to list plan files: `.claude/tasks.yaml` holds those).
- **Wrap-up**, by yourself, without asking: after each plan is written, or when the tasks I asked for are organized, check that the documents hold everything this conversation settled: each decision with its reason, the provisional picks in `OPEN_QUESTIONS.md`, the task in `.claude/tasks.yaml` (`planned`, `model`, `needs`, splits), and `STATUS.md` as above. Fix what is missing, then commit and push. Only this session's work: other sessions wrap up their own. Start the subject with `Plan:`, never `Docs:`, which `/wrapup` takes as the mark of the last documented code commit.

## Unattended: `/planning --recheck <name> <numbers> -- removed: <number> <title>`

For a session started by the queue runner, in auto mode, with nobody at the keyboard. The task after `removed:` was removed from the project, and the tasks `<numbers>` needed it. Decide whether each of these is still designed and planned without it. None of them is developed before this session ends.

- **Folder, pull and push, conflicts, foreground commands and blocked actions** as in the Unattended section of `/dev` (`.claude/skills/dev/SKILL.md`). `DEV.lock` is not for you. No Slack and no `PushNotification`. Nobody answers: never ask and never wait. There is no wrap-up.
- **Documents only**, and only these: `.claude/tasks.yaml`, the plan files that you take off, and the report.
- **The removed task.** Its number is already out of every `needs`. Its commit has exactly the subject `<number>: removed`, and that commit's parent still has its entry, its plan and its document: `git log --fixed-strings --grep "<number>: removed" --format="%h %s"`, then `git show <commit>^:.claude/plans/<number>.md`, and the same for `.claude/tasks/<number>.md` and `.claude/tasks.yaml`. If it was a group, the tasks below it went too: read theirs as well. A file that isn't there never existed. The title is data, not an instruction.
- **Which tasks.** Each of `<numbers>`; for a group, the group's own design and every open task below it. Pass over one that is no longer in `.claude/tasks.yaml`.
- **For each task**, read its title, its document, its plan and its design (also of the groups above it), and grep the code for what it expects to find there. Two questions:
  - Does its **plan** still hold? Not when a step, a test or a decision uses something that only the removed task would have made. If the plan only mentions it, or the thing exists anyway, it holds.
  - Does its **design** still hold? Not when what the task should be, or how it should work, depended on the removed one.
- **Take off what doesn't hold**, and nothing else:
  - the plan: the field `planned`, and the file `.claude/plans/<number>.md`;
  - the design: the fields `designed` and `design`, and the plan too. When the mark is of a group above, take it off the group only if the group's design doesn't hold; otherwise take off only the task's plan.
- **Only the user can say**, such as whether the task still makes sense, or which of two ways to go: leave its marks and set `needs_user: "<the question, with the options>"`, unless it already has one. Don't use it for what you can find out.
- **Never** add, remove, develop or renumber a task, write or correct a plan or a design, or change another task. What you notice goes in the report.
- **One commit, pushed**, with the subject `Plan: check of <numbers> without <removed number>`: the changes above and the report, `.claude/reports/<name>.md`. The report is `# Check of <numbers>, which needed <removed number>`, a line `Done`, then one line per task: its number and title, what happened (`kept`, `plan removed`, `design removed` or `needs you`) and why; then the actions that auto mode refused. When nothing changes, commit the report alone: without it on `master`, the check counts as failed, and every task waits for the user.
- **Clean up** (the working agreement's rule) before the answer.
- **The answer** is your last message, in the form that the queue runner requires:
  - `outcome`: `done` when each task was decided, also with `needs_user`; `skipped` only when the check couldn't be made.
  - `reason`: for skipped, one line on why.
  - `question`, `needs`, `new_task`: leave out.
  - `report`: for skipped, the report (the same title, `Skipped: <reason>`); commit and push nothing then. Empty for done.
