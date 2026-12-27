---
name: dev
description: Start a DEVELOP session (no items), or develop a queue of planned tasks and instructions in this session, in order, with this session's model; manages DEV.lock and TEST.lock. Usage: /dev 8.10 "fix the ping timeout" 8.12
argument-hint: "[<items in order: task numbers or \"quoted instructions\">]"
disable-model-invocation: true
---

## Without items: start a DEVELOP session

If `$ARGUMENTS` starts with `--unattended`, follow the Unattended section below. If `$ARGUMENTS` is empty, make this session a DEVELOP session: changing code, programs, tests and build files. Follow this section (and the queue rules below, when I give items) for the rest of the session and never act outside it. Never parallel. (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`, and `.claude/FAILURE.md`: failures listed there come before new work, unless I say otherwise.
2. Check `.claude/DEV.lock`: if it exists, do not proceed; tell me which task holds it, show its content, and propose deleting it. Never delete it without my OK (a lock left by a session that ended is still a lock).
3. Reply in at most three lines: the track, the limits that matter most, and what you are waiting for from me.

### DEVELOP rules (also for the queue below)

- **Input**: only a pre-planned task (a plan file in `.claude/plans/`) or a clear instruction of what to do. If neither exists, stop and tell me to plan it in a PLAN session (`/planning`).
- **This session develops**, with its own model and context. No subagents: keeping everything in context is fine, and the work stays visible to me. The model is whatever this session runs; if it looks wrong for the task, say so in one line (`/model <name>`), don't block.
- **Design changes need my OK.** If the work reveals something the plan doesn't settle or a change of design (interfaces, structure, anything large), stop and ask me. Never decide it on my behalf. A change outside the plan (e.g. 12.3b's rewrite of the kernel's `gfx.c` reader) is a question to me, never a quiet fix.
- **Time limit.** No commit after ~45 minutes of work on a task: stop and report to me what is done, what blocks, and the options. Don't keep digging.
- **Locks** (files recording the task and start time; never committed, they're in `.gitignore`): `.claude/DEV.lock` is held for the whole development, so two developments never overlap. `.claude/TEST.lock` guards the board and is held only while it is in use: flashing, `kshell-drive.sh`, `make nano-test`; delete it right after, in every outcome (also on a failure or timeout). If `TEST.lock` exists, TEST (or another session) is using the board: keep working on code and host tests, wait, or ask me; never delete it without my OK. Host `make test` needs no lock.
- **Only documents**: an item that changes only documents doesn't take or check `DEV.lock`, and commits only its own files, never `git add -A`: another session may have untested code in the tree.
- **Test mode left on.** After a board run that was killed, or that ended with `TEST MODE IS STILL ON`, run `make board-test-off` (in `kernel/`) before releasing `TEST.lock`. If that fails too, say so in the report (unattended: in the QUEUE_REPORT entry and the Slack message).
- **Hand drives in test mode** (DECISIONS "Hand drives in test mode (17.2f)"): before the first `kshell-drive.sh` command of a task, turn test mode on and reset (`kernel/tools/kshell-drive.sh kshell@1 "testmode on@1" exit@1 reboot@3`; a flash also resets), so nothing you run writes the card's settings. When done with the board, `make board-test-off` (in `kernel/`) before releasing `TEST.lock`. A drive that needs the card's real settings says so in the report and restores what it changed (`config unset`/`config set`).
- **Tests**: iterate with host `make test` and `kernel/tools/kshell-drive.sh` (quick commands over the debug USB port), not with `make nano-test`. Run the board tests the change touches (`make nano-test TESTS="lock queue"`; the names are in `test/nano/tests.txt`) once when the change is done, and again only after a fix for a failure they found: aim for at most 2-3 `nano-test` runs per task. Never the full battery (at most 5 min): that is the TEST track's job. Never commit broken code: the tests that were run must pass. A change that needs a board run and cannot get one (board unreachable, test mode won't switch) is not committed: stop and tell me (unattended: skip and stash; DECISIONS "Board runs that cannot run (16.55)").
- **Commit**: commit and push to master. The message body has `Decisions:` and `Open questions:` sections listing what was settled or left open (the conversation is gone after `/clear`). Delete the task's plan file in the same commit (unless later tasks share it), and in the same commit move the task's row from `TASKS.md` to `.claude/TASKS_DONE.md` under the same section heading, as one `- [x] <number> <what was built, where>; done <date>.` line (never leave a "developed" annotation behind); when it was a split task's last open subtask, move the parent row too. Update the `doc/` pages (API headers, programs, apps, internals) the change adds or affects, following `.claude/DOCUMENTATION.md`, in the same commit. Don't edit other `.claude/` docs, except adding the task's files to the module's Code map (the module file named in the plan); the wrap-up does the rest, as a separate `Docs:` commit.
- **Wrap-up**: when the work I asked for is pushed (after the last item of a queue, or when a queue stops, for the items already pushed), read `.claude/skills/wrapup/SKILL.md` and follow it for this session's commits, without asking and before deleting `DEV.lock`. If I answer an open question after it, write the answer in the documents right away, as another `Docs:` commit.
- **Slack**: after the push, and whenever blocked on a question for me, run `scripts/notify-slack.sh "<message>"` (posts to #claude and pings my phone). Short, key point first: `*Done* <task>` plus a brief description of what was implemented (not the test results), or `*Question* <task>` plus the question. Slack formatting (`*bold*`, backticks, •). If it fails, say so; don't skip silently.

## Unattended: `/dev --unattended <item> [note: <text>]`

Started by `.claude/skills/dev/queue.sh` (one interactive session per item, with nobody at the keyboard, while I sleep). It develops exactly one item under the queue rules below, with these overrides:

- **Note.** Text after `note:` is my instruction for this item, written when I queued it: follow it on top of the plan, and where they conflict, the note wins. If the note leaves a question open, skip as below.
- **Nobody answers questions.** Never ask and never wait. Skip the "outside the repo is ready?" question: if the plan's "Needs" lists something not confirmed in the plan, `STATUS.md` or `TASKS.md`, skip the item.
- **Skip instead of stopping.** Where the rules say to stop and ask me (design question, change outside the plan, missing plan file, ambiguous instruction, tests still failing after your own attempts, the ~45-minute limit, a push error), skip the item: run `git stash push -u -m "queue: <item> skipped"` if the tree has changes, delete `TEST.lock` if you took it, and record the item as SKIPPED. Never decide a question on my behalf to avoid skipping.
- **Dependencies.** Read `.claude/QUEUE_REPORT.md` first. If the item depends on an item recorded there as SKIPPED or FAILED (its plan or `TASKS.md` says it builds on it), skip it too, reason "depends on <item>".
- **Locks.** `DEV.lock` belongs to the driver: don't take, check or delete it. If `TEST.lock` is held by someone else, wait for it up to 30 minutes, checking every few minutes, then skip.
- **Run slow commands in the foreground.** Run `make`, `make test` and `make nano-test` as plain foreground Bash calls (raise the timeout if needed, up to 3600000 ms). The queue's hook refuses background commands, `Monitor` and `ScheduleWakeup`. Don't start them in the background and poll with `until ! pgrep ...; do sleep; done` loops: that wastes up to 10 minutes per wait.
- **Board runs only where the host can't see the change.** If the item changes only code that host tests cover (pure `sdk/` widget or library code, with no kernel, program, window manager or build-file change), skip flashing and the board run, and say "no board run: host-only change" in the report. Otherwise run the board files the change touches, as in the rules above.
- **Wrap-up**: do it for the item, after its push and before the report. For a skipped item there is none. Where the wrap-up would ask me, leave that point out and put the question in the report.
- **Report**: append to `.claude/QUEUE_REPORT.md` (never committed) one entry: `## <item>`, then a line starting `DONE <hash>` or `SKIPPED: <reason>`, then the tests run and their result, and the decisions and open questions. Write it last: the driver takes it as the end of the item and closes the session (for a skip: the exact question for me, the options you see, and the stash name). Just before writing it, run `scripts/notify-slack.sh` with `*Done*`/`*Skipped*`, the item plus a brief description of what was implemented (not the test results), or the reason (the driver also sends a push at the end).

## With items: develop a queue

Develop the items in `$ARGUMENTS` sequentially, in the order given, in this session.

### Arguments

- An item is either a task number (e.g. `8.10`, developed from its plan file) or an instruction in double quotes (e.g. `"fix the ping timeout in nc"`, developed from the instruction alone, with no plan file). Example: `/dev 8.10 "fix the ping timeout" 8.12`.
- Consecutive task numbers that share one plan file can be joined with `+` (e.g. `/dev 9.2.2+9.2.3 9.2.4`): developed in order, one commit per task, the shared plan file deleted in the last commit.

### Queue rules

- Before starting, run `git pull --rebase --autostash` (I may have worked on another computer), and again before each item. Then find the plan file of each task-number item (`TASKS.md` annotates the task with `.claude/plans/<topic>.md`). If any task number has no plan file, say which and stop. Instruction items need no plan file. For a `+` group, check that every task is annotated with the same plan file; if not, say so and stop.
- Ask me whether anything outside the repo that the plans depend on (e.g. the graphics card's firmware) is ready; do not start if a plan's "Needs" section lists something unconfirmed.
- Take `.claude/DEV.lock` (task list and start time) before the first item that changes more than documents. If it already exists, stop, show me its content and propose deleting it. Delete it after the last item has been pushed and the wrap-up is done. If the queue stops on a failure, leave `DEV.lock` in place and tell me.
- For each item: read CLAUDE.md and `.claude/STATUS.md` (once per session), the plan (or the instruction), the `doc/` pages for what it touches (current behavior; `doc/README.md` lists them all) and only the module files it names; if a module file has a **Code map**, read it first and open only the source files you need. Follow the plan and do not depart from it. For an instruction item, do what it says and nothing more; if it needs a decision that is mine (interfaces between modules, module structure, any large change) or is ambiguous, ask.
- Stop the whole queue on the first failure you cannot fix (tests still failing after your own attempts, a push error) or a question that needs me. Show me what happened and wait.
- If you hit the 5-hour usage limit (HTTP 429), it is not trouble: continue once the limit resets.
- Report briefly after each item (commit hash, tests run and result); don't narrate the work in between.
- **Phone notification**: when the queue ends or stops waiting for me, call `PushNotification` (load it with ToolSearch `select:PushNotification` if its schema is not available) with a one-line message: all items done and pushed, or stopped (failure, design question, lock) and why. Send it right before the final summary or question. If the tool is unavailable or fails, say so in one line and carry on.
- When all are done, give me one summary: per item, the commit hash, minimal test result, and the decisions and open questions it recorded. Say that no `TEST.lock` is left, so a TEST session can run the full battery, and give the hash of the wrap-up's `Docs:` commit.
