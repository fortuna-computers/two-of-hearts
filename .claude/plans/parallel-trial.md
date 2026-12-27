# Trial: unattended sessions in worktrees (6.9b)

Goal: learn what a Claude session does in a worktree beside the main folder, before the queue is written for it (6.9c). No product code. Ends with a report to Andre and the answers written in `.claude/plans/parallel-queue.md`, "Found by the trial".

Decisions: DECISIONS "Parallel developments (6.9)".

Needs Andre near, for a dialog that may ask to trust the new folder. Run it from tmux.

## Steps

1. Two folders:
   ```
   git fetch
   git worktree add -B queue-1 ../two-of-hearts-queue-1 origin/master
   git worktree add -B queue-2 ../two-of-hearts-queue-2 origin/master
   ```
2. In each, in its own tmux window, an interactive session started as `run_session` in `.claude/skills/dev/queue.sh` does it: `--remote-control`, `--permission-mode auto`, `--session-id`, and the same `--settings` with the Stop hook and `queue-guard.py`. The marker and the guard are given with absolute paths of the main folder. The prompt is a plain instruction, not `/dev`: run `make test`, try a background command (the guard must refuse it), write a line in a file of the main folder's `.claude/queue-logs/`, and end the turn.
3. Both at the same time.
4. One of them then writes the answers in `parallel-queue.md`, commits, and pushes with `git push origin HEAD:master`. That also tries the push from a worktree in the mode `auto`.

## Questions to answer

- Does the dialog about trusting the folder appear, once per folder or each time? (`~/.claude.json` keeps the answer per folder; only the main one is there.)
- Do the hooks run, and does the marker appear in the main folder?
- Where is the transcript? Expected: `~/.claude/projects/` with the worktree's path, `/` replaced by `-`.
- May the session write in the main folder's `.claude/queue-logs/` in the mode `auto`? If not, reports go in the worktree and the driver fetches them.
- Does the mode `auto` let it commit, rebase and push to `master`?
- Do the session's memory tools show this project's memories from there?
- `make test` in both at once: does everything pass, how long does it take, and how long does the first build take?
- Do both appear in the Claude app with their names?

Leave the two worktrees: 6.9c uses them. If an answer makes the design of 6.9c impossible, stop and ask Andre.
