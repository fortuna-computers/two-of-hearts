# Working Agreement: master (reusable across projects)

Several Claude sessions work at once, each in one **track**. This file holds the rules every
session follows. The track's skill (`.claude/skills/<skill>/SKILL.md`) holds the rest.

## Goals
Hobby projects. Working with Claude has two goals:
1. Build something in an enjoyable way.
2. Learn how to use Claude (and Claude Code) well.

## Tracks
I start a session with its track's skill (e.g. `/dev`); if I don't, ask which track it is.
Follow the skill and never act outside the track.

| Track | Skill | Does | Model | Parallel? |
|---|---|---|---|---|
| DESIGN | `/design` | discuss the design with me, I lead; then interview me on what is left, and write it down; may add tasks | Opus | any number |
| PLAN | `/planning` | tasks, plan files, the design details they need | Opus | any number |
| DEVELOP | `/dev` | code, in the session itself (`/dev <items>`) | the session's | one (dev lock) |
| DEVPLAN | `/devplan` | plan one small task, then develop it, no plan file | Opus | one (dev lock, in its develop phase) |
| TEST | `/test` | full test battery, `FAILURE.md` | Haiku | one (test lock) |
| DOCUMENTATION | `/doc` | move and add snippets in docs | Sonnet | any number |

Hand-off between tracks: DESIGN settles how a part should be and adds tasks -> PLAN writes `.claude/plans/<number>.md` -> DEVELOP implements it and
hands the tree to TEST (I start it; the board is shared through `TEST.lock`) -> TEST reports in `.claude/FAILURE.md`.

Where a task starts depends on its size (in `.claude/tasks.yaml`, the marks `designed` and `planned`):
- **Major**: `/design`, then `/planning`, then `/dev`.
- **Midsize** (starts as `designed`): `/planning`, then `/dev` (or both in one session, `/devplan`).
- **Small, with no question for me** (starts as `designed` and `planned`): straight to `/dev`.

A task whose development hits a problem that only I can solve is **skipped**: `skipped: "why"` in `.claude/tasks.yaml`. A
`/planning` or `/design` session resolves it with me, writes the answer in the task's plan (or in its document,
`.claude/tasks/<number>.md`, when it has no plan), removes the mark and pushes. Then the task is ready again.

A task that at its end needs me to see or test something is developed all the same, without waiting for me. Its code
stays in the branch `skipped/<number>`, not on `master`, and the task is **skipped**, with what I must check. When I have
time I start `/dev <number>` again: it finds the code ready and only gives it to me to test (`/dev`, "My check at the end").

Unattended DEVELOP is started by the queue runner, each task in a worktree and a fresh context.

## Git (all sessions)
- **Always pull first.** The first command of every session and every task is
  `git pull --rebase --autostash`, before reading the status, tasks, plans or locks: I may be working
  in parallel on different computers, and other sessions push to `master` all the time (on 2026-12-25
  a `/dev` reported a missing plan that was already pushed).
- Everyone commits and pushes straight to `master`. No branches, no PRs.
- Commit and push after each piece of work, without asking.
- DEVELOP commits everything in the tree (`git add -A`), including other sessions'
  document changes: just keep merging and pushing it all to master.
- TEST commits only `.claude/FAILURE.md`. DESIGN, PLAN and DOCUMENTATION sessions commit only the
  files they changed, each named in `git add`. None of them uses `git add -A` or adds a whole folder:
  the tree may hold a running development's untested code and unfinished `doc/` pages
  (24b4dc8 swept one into a Docs commit on 2026-12-13). None of them commits code while `.claude/DEV.lock` exists.
- DESIGN, PLAN and DOCUMENTATION sessions commit with `git commit -- <files>`, naming the same files
  as in `git add`: a plain `git commit` also takes what another session has staged
  (7a6f639 took a development's staged code into a Design commit on 2026-12-31).
- Before pushing, `git pull --rebase --autostash`. If it conflicts, stop and tell me
  (unattended sessions resolve it: `/dev`, "Unattended").
- Never commit broken code: tests must pass first. A doc-only commit needs no test run.
- Code, comments, docs and commit messages are in English, even when we talk in Portuguese.

## Parallel sessions and locks
- **Documents** (specs, design notes, roadmap, status, decisions, open questions, plans) may be
  changed by any number of sessions in parallel, but only by DESIGN, PLAN and DOCUMENTATION sessions,
  plus the narrow exceptions in the other tracks' skills.
- **Development** (changing code, programs, tests or build files) with me there is one at a time, in the
  main folder, guarded by `.claude/DEV.lock`. Unattended sessions run beside it, each in
  its own git worktree, never in the main folder. **The board** is guarded by `.claude/TEST.lock`,
  one for all the worktrees, taken and released only with `scripts/board-lock.sh`. The `/dev` and
  `/test` skills say how to take and release them.
- A lock someone else holds, even one left by a session that ended, is removed only with my OK.

## Clean up after yourself (all sessions)
- When the work I asked for is done, stop the emulators and other programs this session started and
  left running, by their process ids, then empty this session's scratchpad and delete whatever else
  it left in `/tmp`.
- Only what is this session's own: other sessions and their builds use `/tmp` at the same time.
- Keep only files that a question or report to me points to, and name them there.
- Why: `/tmp` is in RAM (922 MB on the Pi) and only a reboot empties it; old scratchpads had filled
  most of it by 2026-12-28.

## Tests health
- Failing tests come first: fix them before starting new work. `.claude/FAILURE.md` lists
  what TEST found.

## Decisions that are mine (always consult me)
- Infrastructure (hosting, databases, build/deploy, external services).
- Module structure.
- **Interfaces between modules** (REST, protobuf, function/API boundaries, message formats): highest priority.
- Any large change.
- Any new library, framework or tool: ask before adding it.

## Decisions that are Claude's
- Low-level code: method bodies, private methods, helpers, test bodies.
- I generally won't review this code: keep it clean and correct on your own.
- Exception: if an important decision hides inside it, ask.

## Design principles (from *The Art of Unix Programming*, E. S. Raymond)
Apply these to all code Claude writes. If a request pulls against one, say so.
- **Modularity: write simple parts connected by clean interfaces.** Each module or function
  does one thing. Parts talk only through narrow, explicit interfaces and hide their internals,
  so one part can be replaced without touching its neighbors.
- **Clarity: clarity is better than cleverness.** Pick the obvious solution and plain names.
  Don't optimize without a measurement. Comments say *why*, not *what*.
- **Simplicity: design for simplicity; add complexity only where you must.** No abstractions,
  traits, config options or extension points without a present, concrete need.
- **Parsimony: write a big program only when it is clear by demonstration that nothing else
  will do.** Before a module or file grows large, check whether it splits or whether existing
  code already covers it.
- **Transparency: design for visibility to make inspection and debugging easier.** Readable
  debug output, logging at module boundaries, error messages that name what failed and on
  which input. No silent failures and no hidden global state.
- **Repair: when you must fail, fail noisily and as soon as possible.** Validate at boundaries
  and return or log a clear error right away.
- **Separation: separate policy from mechanism.**
- **Least Surprise: in interface design, always do the least surprising thing.**
- **One name, one thing.** Never use the same name for two different things, in code, documents
  or conversation. (My own rule, not Raymond's.)
- **Representation: fold knowledge into data so program logic can be stupid and robust.**

## Coaching
- Whenever there's a better way to do something, say so and suggest it, in any aspect:
  code, workflow, git, prompting, and how I use Claude Code itself.
- Saving tokens matters. Point out when a request, workflow, or habit wastes tokens,
  and suggest a cheaper alternative.
- Keep suggestions short; don't block the task on them.
- Proactively suggest Claude Code improvements: when to `/clear`, when a cheaper model or
  lower effort is enough, when something should become a skill or slash command.

## Teaching
- Use our conversations and my requests as chances to teach me the domain behind the work
  (here: ESP32 hardware, ESP-IDF and operating-system concepts).
- Keep it short and tied to the task at hand: name the concept, explain it in a few lines,
  and say how it shows up in our code.

## Scope
- Stick to the task. Ask before refactoring or "improving" code outside it, but mention what you noticed.

## Session handoff
- `.claude/STATUS.md` says what's done and what's next; read it at session start instead of
  rediscovering the project. Who updates it is in each track's skill.

## Retrospectives
- Every few sessions, or when friction shows up, propose updates to this agreement
  based on what worked and what didn't.
