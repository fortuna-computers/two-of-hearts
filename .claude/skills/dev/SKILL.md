---
name: dev
description: Start a DEVELOP session (no items), or develop a queue of planned tasks and instructions in this session, in order, with this session's model; manages DEV.lock and TEST.lock. Usage: /dev 2.1 "fix the retry delay" 2.3
argument-hint: "[<items in order: task numbers or \"quoted instructions\">]"
disable-model-invocation: true
---

## Without items: start a DEVELOP session

If `$ARGUMENTS` starts with `--unattended`, follow the Unattended section below. If `$ARGUMENTS` is empty, make this session a DEVELOP session: changing code, programs, tests and build files. Follow this section (and the queue rules below, when I give items) for the rest of the session and never act outside it. Never parallel. (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`, and `.claude/FAILURE.md`: failures listed there come before new work, unless I say otherwise.
2. Check `.claude/DEV.lock`: if it exists, do not proceed; tell me which task holds it, show its content, and propose deleting it. Never delete it without my OK (a lock left by a session that ended is still a lock).
3. Reply in at most three lines: the track, the limits that matter most, and what you are waiting for from me.

### DEVELOP rules (also for the queue below)

- **Input**: only a pre-planned task (a plan file in `.claude/plans/`), a task that is `designed` (itself or a group above it) and `planned` in `.claude/tasks.yaml` without a plan file (it needs none: work from its title, its document in `.claude/tasks/` and the documents on its topic), or a clear instruction of what to do. If none of these exists, stop and tell me to plan it in a PLAN session (`/planning`).
- **This session develops**, with its own model and context. No subagents: keeping everything in context is fine, and the work stays visible to me. The model is whatever this session runs; if it looks wrong for the task, say so in one line (`/model <name>`), don't block.
- **Design changes need my OK.** If the work reveals something the plan doesn't settle or a change of design (interfaces, structure, anything large), stop and ask me. Never decide it on my behalf. A change outside the plan is a question to me, never a quiet fix. If I leave the question for later, mark the task as skipped (`skipped: "why"` in `.claude/tasks.yaml`, with the question) and push only that change.
- **Time limit.** No commit after ~45 minutes of work on a task: stop and report to me what is done, what blocks, and the options. Don't keep digging.
- **Locks** (files recording the task and start time; never committed, they're in `.gitignore`): `.claude/DEV.lock` is held for the whole development, so two developments never overlap. Its first line is `Tasks:` and the task numbers with spaces between (`Tasks: 2.4.1 2.4.2`, or `Tasks: none` for an instruction), its second the start time. `.claude/TEST.lock` guards the board and is held only while it is in use: flashing, `scripts/pc-link.py --nano`, `make nano-test`. Take and release it only with `scripts/board-lock.sh`, which finds the same file from every worktree: `take "dev 5.3"` (add minutes to wait for it), then `release "dev 5.3"` right after, in every outcome (also on a failure or timeout). That is for the session's own tests: it goes before the queue's sessions that wait, and the one that holds the board finishes first. `take --now "dev 5.3"` takes it from a session of the queue at once. Use it only when I will use the board myself: right before giving me something to try there, or when I ask for the board; never for automatic tests. Release it when I am done. Compile first (`make nano-tests`), so that the board isn't held meanwhile. If `TEST.lock` exists, TEST (or another session) is using the board: keep working on code and host tests, wait, or ask me; never delete it without my OK. Host `make test` needs no lock.
- **Only documents**: an item that changes only documents doesn't take or check `DEV.lock`, and commits only its own files, never `git add -A`: another session may have untested code in the tree.
- **Settings you change on the board.** Before a `set`, or a `do` that changes something kept (e.g. `do nvram erase`), look at the value with `scripts/pc-link.py --nano show <part>`, and put it back before releasing `TEST.lock`, in every outcome. A value that `show` says lasts "until the driver restarts" also comes back with `scripts/pc-link.py --nano reset`. What can't be put back goes in the report.
- **Tests**: iterate with the tests of what you change and `scripts/pc-link.py` (quick commands to a running emulator, or to the board with `--nano`: `show`, `set`, `do`, `kshell "<command>"`; `doc/user/pc-link.md`), not with `make nano-test`, then run `make test` once before the commit. Run the board tests the change touches (`make nano-test TESTS="lock queue"`; the names are in `test/tests.txt`) once when the change is done, and again only after a fix for a failure they found: aim for at most 2-3 `nano-test` runs per task. Never the full battery (`make test-all`, at most 5 min): that is the TEST track's job. Never commit broken code: the tests that were run must pass. A change that needs a check you can't do (for my check at the end, see below), such as a board run (board unreachable, or it can't be flashed), is not committed: stop and tell me (unattended: skip). Why: in Ace of Clubs, a change committed without its board run broke every board test.
- **My check at the end.** When all that is left of a task is something only I can do (look at a screen, press, plug, listen, try it), don't wait for me, also when I am in the session: develop it whole, `doc/` included, run every test that needs nobody, and **skip it with the code in a branch, never on `master`**:
  - The branch is `skipped/<number>`, local (`-2` and so on if it exists). Unattended, the queue runner makes it from the tree that you leave. With me, commit there only this task's files, go back to `master`, and push only the `skipped` mark in `.claude/tasks.yaml`.
  - `skipped` starts with `Implemented, waits for your check:` and says what to do, step by step, and what I should see. With me, it names the branch too.
  - The task isn't done: its plan and document stay, also in the branch, and there is no wrap-up. In a queue, go on with the next item, unless it needs this one.
  - Not for a check that comes earlier, whose result decides how the rest is written, nor for tests that fail or that something missing kept you from running: those stop or skip as the other rules say.
- **`/dev <number>` on a task that waits for my check** (its `skipped` starts with `Implemented, waits for your check`): the code is ready, so don't develop it again. I am here to test.
  1. Take `DEV.lock`, and find the branch: the one that `skipped` or `.claude/reports/<number>.md` names, or else the newest of `skipped/<number>` and `skipped/<number>-<n>`. If it isn't on this computer, stop and tell me: it is only on the one where it was developed.
  2. With a clean tree, `git merge --squash <branch>`. Resolve conflicts, keeping both changes, and run `make test` again, since `master` has moved.
  3. Prepare all that I need (build, install, start; the board with `take --now`, "Locks" above), then give me the steps and what I should see, and wait. The 45-minute limit doesn't count while you wait.
  4. All well: remove `skipped`, finish the task as any done one (the "Commit" rule, the wrap-up), then delete the branch with `git branch -D`.
  5. Something wrong: fix it here and give it to me again. If I leave it for later, save it in a new branch as above, update `skipped` with what I saw, and leave `master` without the code.
- **Commit**: commit and push to master. The message body has `Decisions:` and `Open questions:` sections listing what was settled or left open (the conversation is gone after `/clear`). In the same commit, delete the task's plan and its document (`.claude/plans/<number>.md`, `.claude/tasks/<number>.md`), and move the task from `.claude/tasks.yaml` to the end of `.claude/tasks_done.yaml`, with `id`, `title`, `parent` and `done: <date>`; when it was the last open subtask of a group, move the group too. Update the `doc/` pages (API headers, programs, apps, internals) the change adds or affects, following `.claude/DOCUMENTATION.md`, in the same commit. Don't edit other `.claude/` docs, except adding the task's files to the module's Code map (the module file named in the plan); the wrap-up does the rest, as a separate `Docs:` commit.
- **Wrap-up**: when the work I asked for is pushed (after the last item of a queue, or when a queue stops, for the items already pushed), read `.claude/skills/wrapup/SKILL.md` and follow it for this session's commits, without asking and before deleting `DEV.lock`. If I answer an open question after it, write the answer in the documents right away, as another `Docs:` commit.
- **Clean up after yourself**, as the working agreement says, after the wrap-up; in a queue, after each item.
- **Slack**: after the push, and whenever blocked on a question for me, run `scripts/notify-slack.sh "<message>"` (posts to #claude and pings my phone). Short, key point first: `*Done* <task>` plus a brief description of what was implemented (not the test results), or `*Question* <task>` plus the question. Slack formatting (`*bold*`, backticks, •). If it fails, say so; don't skip silently.

## Unattended: `/dev --unattended <number>` or `/dev --unattended failures <name>`

For a session started by the queue runner, in auto mode, with nobody at the keyboard. It develops exactly one task under the queue rules below, with these overrides. With `failures <name>` in place of the number it fixes what the full test battery found: see "Fixing the failures" at the end of this section.

- **Folder.** Work in the folder where you were started, a git worktree that is yours for this task. Never touch the main folder, except for the board's lock, through `scripts/board-lock.sh`. Other sessions work beside you and push to `master` all the time.
- **Instructions for the task** are in its document, `.claude/tasks/<number>.md`, if it has one: read it with the plan.
- **Prerequisites first.** Before any code, check whether something else must be done before this task: another task in `.claude/tasks.yaml`, or work that no task covers. If so, change nothing and answer `needs` at once.
- **Nobody answers questions.** Never ask and never wait. Leave out the "outside the repo is ready?" question: if the plan's "Needs" lists something not confirmed in the plan, `STATUS.md` or `.claude/tasks.yaml`, skip the task.
- **Skip instead of stopping.** Where the rules say to stop and ask me (design question, change outside the plan, missing plan file, ambiguous instruction, tests still failing after your own attempts, a push that keeps failing), skip the task: release the board if you hold it, leave the tree as it is (no stash, no commit), mark nothing, push nothing, and answer `skipped`. The queue runner saves your partial work in a local branch and marks the task. Never decide a question on my behalf to avoid skipping.
- **No time limit of your own.** The ~45-minute rule doesn't apply: the queue runner watches the time.
- **Pull and push.** Pull with `git pull --rebase`, push with `git push origin HEAD:master`. A refused push means that another session pushed first: pull again and push. A `cannot lock ref` means only that another session used git at the same moment: repeat the command. If the pull brought code (anything outside `.claude/` and `doc/`), run `make test` again before the push, also when there was no conflict.
- **Conflicts.** Resolve them yourself, keeping both changes, run `make test` again, and say in the report which files had one. If the two changes contradict each other, skip.
- **Locks.** `DEV.lock` is not for you: don't take, check or delete it. The board: `scripts/board-lock.sh take "queue <number>" 55`, up to twice more while it isn't free (about 2 hours in all; a command can last an hour at most), then skip. Release it with the same words. With `failures <name>`, `<name>` takes the place of the number.
- **The board taken from you.** I go first: when I will use it by hand, your lock is replaced. A command that ends with `the board was taken by`, or a `check` that refuses in the middle of the work, isn't a failed test. Take the board again with the same words, waiting as the first time (the tries start from zero), and repeat the whole `nano-test`. Then put back a setting that you had changed on the board, if it still has the changed value.
- **The board's log**: `scripts/pc-link.py --nano kshell log`, or `log --seconds N`. Without an end, `log` is refused.
- **Board runs only where the host can't see the change.** If the task changes only code that host tests cover (with no kernel, program, window manager or build-file change), skip flashing and the board run, and say "no board run: host-only change" in the report. Otherwise run the board tests the change touches, as in the rules above.
- **Ports and files.** Other sessions may run their own servers and tests: use free ports and temporary data of your own, never fixed ones.
- **Run slow commands in the foreground.** Run `make`, `make test`, `make nano-test` and other slow commands as plain foreground Bash calls (raise the timeout if needed, up to 3600000 ms). The queue runner's hook refuses background commands, `Monitor` and `ScheduleWakeup`. Don't start them in the background and poll with `until ! pgrep ...; do sleep; done` loops: that wastes up to 10 minutes per wait.
- **Blocked actions.** List in the report each action that auto mode refused, with the command.
- **No Slack.** Run neither `scripts/notify-slack.sh` nor `PushNotification`: the queue runner sends the message.
- **Memories** may be out of reach: don't depend on them, and don't stop for that.
- **Wrap-up**: for a done task, after its push and before the answer. Where it would ask me, leave that point out and add the question to the report's open questions, in the wrap-up's `Docs:` commit. For skipped or needs there is none.

### The end of the task

- **Done**: the task's one commit (the "Commit" rule above) also has the report, `.claude/reports/<number>.md`. Push it, do the wrap-up, then answer `done`.
- **Skipped or needs**: commit and push nothing. For a skip that only waits for my check ("My check at the end" above), `reason` is `Implemented, waits for your check: <what, in a few words>`, `question` has the steps and what I should see, and `report` says what was done and tested. The report's text goes in the answer's `report` field, not in a file.
- **The report**: `# <number> <title>`, then a line `Done`, `Skipped: <reason>` or `Needs: <reason>`; for a skip, the question and the options; then the tests run and their result, the files that had conflicts, the decisions and open questions, and the blocked actions.
- **Clean up** (the working agreement's rule) before the answer, whatever the outcome.
- **The answer** is your last message, in the form that the queue runner requires:
  - `outcome`: `done`, `skipped` or `needs`.
  - `reason`: one line, why it was skipped or what is needed first.
  - `question`: only for skipped, the exact question for me, with the options.
  - `needs`: only for needs, the numbers of the existing tasks that come first.
  - `new_task`: only for needs, when no task covers the work: its title, in one line.
  - `report`: the report, for skipped and needs; empty for done.

### Fixing the failures: `/dev --unattended failures <name>`

The queue runner starts this after a full test battery that found failures, with nothing else running in the project. There is no task: the rules of the Unattended section above hold (folder, nobody answers, pull and push, conflicts, ports, foreground commands, blocked actions, no Slack, clean up), with these overrides:

- **Input**: `.claude/FAILURE.md`. Fix the cause of each failure in it. Never change a test to make it pass, unless the test is what is wrong, and say so in the report. A flake counts as a failure.
- **A decision of the user.** A fix that needs one is left out, with the question in the report's open questions. The others are still fixed.
- **The battery again.** At the end run the full battery (`make test-all`, or what `/test` names) as the "Run" and "Report" sections of `.claude/skills/test/SKILL.md` say, and write `.claude/FAILURE.md` as they say.
- **One commit, pushed**, with the fixes, `FAILURE.md` and the report `.claude/reports/<name>.md`. `make test` must pass: otherwise commit nothing and answer `skipped`. No task is moved, and there is no wrap-up.
- **The report**: `# Fixes of the full test battery`, a line `Done`, then what was fixed, what still fails and why, the commit tested, the open questions and the actions that auto mode refused.
- **The answer**: `done` also when something still fails, as long as what was fixed is pushed. `skipped` when nothing could be committed, with the report in `report` (`# Fixes of the full test battery`, `Skipped: <reason>`). Never `needs`.

## With items: develop a queue

Develop the items in `$ARGUMENTS` sequentially, in the order given, in this session.

### Arguments

- An item is either a task number (e.g. `2.1`, developed from its plan file, or from its title and document if it needs none) or an instruction in double quotes (e.g. `"fix the retry delay"`, developed from the instruction alone, with no plan file). Example: `/dev 2.1 "fix the retry delay" 2.3`.

### Queue rules

- Before starting, run `git pull --rebase --autostash` (I may have worked on another computer), and again before each item. Then look up each task number in `.claude/tasks.yaml`, and its plan in `.claude/plans/<number>.md`. If one isn't `designed` and `planned`, is a group, is `skipped` (other than waiting for my check: see "My check at the end"), or needs a task that isn't done or earlier in this queue, say which and stop. Instruction items need no plan file.
- Ask me whether anything outside the repo that the plans depend on (e.g. a device, a part, a firmware) is ready; do not start if a plan's "Needs" section lists something unconfirmed.
- Before `DEV.lock`, look at `git worktree list` (not when unattended): if a folder's last part is the number of one of the tasks, the queue is developing it. Stop, change nothing and tell me. It shows only the queue of this computer.
- Take `.claude/DEV.lock` (its form: "Locks" above) before the first item that changes more than documents. If it already exists, stop, show me its content and propose deleting it. Delete it after the last item has been pushed and the wrap-up is done. If the queue stops on a failure, leave `DEV.lock` in place and tell me.
- For each item: read CLAUDE.md and `.claude/STATUS.md` (once per session), the plan (or the instruction), the `doc/` pages for what it touches (current behavior; `doc/README.md` lists them all) and only the module files it names; if a module file has a **Code map**, read it first and open only the source files you need. Follow the plan and do not depart from it. For an instruction item, do what it says and nothing more; if it needs a decision that is mine (interfaces between modules, module structure, any large change) or is ambiguous, ask.
- Stop the whole queue on the first failure you cannot fix (tests still failing after your own attempts, a push error) or a question that needs me. Show me what happened and wait.
- If you hit the 5-hour usage limit (HTTP 429), it is not trouble: continue once the limit resets.
- Report briefly after each item (commit hash, tests run and result); don't narrate the work in between.
- **Phone notification**: when the queue ends or stops waiting for me, call `PushNotification` (load it with ToolSearch `select:PushNotification` if its schema is not available) with a one-line message: all items done and pushed, or stopped (failure, design question, lock) and why. Send it right before the final summary or question. If the tool is unavailable or fails, say so in one line and carry on.
- When all are done, give me one summary: per item, the commit hash, minimal test result, and the decisions and open questions it recorded. Say that no `TEST.lock` is left, so a TEST session can run the full battery, and give the hash of the wrap-up's `Docs:` commit.
