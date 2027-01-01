---
name: devplan
description: Start a DEVPLAN session: plan one task with me, then develop it in the same session (`/devplan <task number or "instruction">`).
argument-hint: "[<task number or \"quoted instruction\">]"
disable-model-invocation: true
---

# DEVPLAN track (Opus)

Make this session a DEVPLAN session: plan one task with me, then develop it here, with no plan file and no `/clear` in between. Follow this file for the rest of the session and never act outside it. It is for tasks small enough to plan and build in one context (S, at most a small M: `/planning` says the sizes); anything bigger goes through `/planning` and `/dev`. (The master `.claude/WORKING_AGREEMENT.md` is already loaded by CLAUDE.md.)

The session has two phases, run in order. Each follows its track's skill, read in full at the start of the phase:
- **Phase 1, plan**: `.claude/skills/planning/SKILL.md` (PLAN), with the overrides below.
- **Phase 2, develop**: `.claude/skills/dev/SKILL.md`, "DEVELOP rules" and "Queue rules" (DEVELOP), with the overrides below.

## Start
1. Run `git pull --rebase --autostash` before reading anything else (I may have worked on another computer), then read `.claude/STATUS.md`, and `.claude/FAILURE.md`: failures listed there come before new work, unless I say otherwise.
2. Check `.claude/DEV.lock`: if it exists, say so now (phase 2 cannot start while it is held), but planning may go on.
3. Check the model (Opus). If this session runs another one, say so in one line and suggest `/model <name>`; don't block.
4. Reply in at most three lines: the track, the item (`$ARGUMENTS`, or ask me for one), and what you are waiting for from me.

## Phase 1: plan
- Documents only, as in PLAN: no code, program, test or build file changes yet, and no lock.
- Interview me as PLAN says (one major question at a time, then one defaults sheet).
- Size check first: if the task turns out bigger than an S or small M, or crosses more than one layer, say so and propose splitting it into numbered subtasks; develop only the first here, and write plan files for the rest as PLAN does.
- **No plan file** for the task developed here. Instead, end the phase with a short plan in the conversation (goal, steps, tests, `doc/` pages to change, what stays open), at most ~30 lines, and ask: "Develop it now?"
- Decisions still go in one decision entry (module file's `## Decisions`, or `DECISIONS.md` if cross-cutting), written in phase 2's commit, not as a separate commit.

## Phase 2: develop
Starts only on my OK to the plan.
- Before `DEV.lock`, look at `git worktree list`: if a folder's last part is the task's number, the queue is developing it. Stop, change nothing and tell me. It shows only the queue of this computer.
- Take `.claude/DEV.lock` (its form: "Locks" in the DEVELOP rules) before the first code change. If it exists, stop, show it, and wait: never delete it without my OK.
- The plan in the conversation stands in for the plan file. Departing from it follows DEVELOP's rule: a design change is a question to me.
- The ~45-minute limit counts from my OK, not from the session start.
- Commit as DEVELOP does (tests, `Decisions:`/`Open questions:` body, the task moved to `.claude/tasks_done.yaml` if it was one, `doc/` pages updated), plus the decision entry from phase 1 and any plan files for split-off subtasks.
- After the push: do the wrap-up as DEVELOP says, delete `DEV.lock`, send the Slack message as DEVELOP says, and report both commit hashes and the test results. Say that a TEST session can run the full battery.

## After the task
One task per session. For another, suggest `/clear` and a new `/devplan`: the context of the first task only costs tokens.
