# Copies by programs, and their jobs (7.7c)

Goal: programs call `file_copy` and `file_move`; `/proc/12/jobs/1` shows the progress, and removing it cancels. After 7.7b and 7.8b4.

Decisions: `modules/kernel/copy.md`.

## Calls (`kernel/process/calls-files.c`)

`file_copy` and `file_move`, with the next numbers of `calls.h`: two paths (`copy_text_in`, up to 1,023 bytes) and `replace`. For programs, in `test/programs/resources.h`.

**A program that is stopped** waits for its call to end (`doc/internals/calls.md` "Stopping a program"), so its end cancels all its copies: `jobs_cancel(Process *)`, called where the process becomes `ending`, wakes nothing, since the copy looks for it at each piece. A copy begun after that ends at once. One that is already removing originals goes on to the end.

## Jobs (`kernel/process/jobs.h`, `.c`)

```c
Error job_start(Process *process, const char *action, const char *from, const char *to, Job **job);
void job_end(Job *job);
```

- A `Job` has the `CopyProgress`, the texts and the lowest free number, from 1, in a list of its `Process`. It counts users as `Process` does (7.8a4): who has it open after the end gets `ERROR_GONE`.
- It is in the list from the start, but shown only from `COPY_RUNNING` on, so a move within one device never appears.
- In `kernel/process/folder.c`: `12/jobs`, a folder that is always there, in the `list` of `12`, and can't be created, removed or renamed. `12/jobs/1`: a database, without `update`: `action` (`"copy"`, `"move"`), `from`, `to` (as the program gave them), `done`, `total`.
- `update` of `12/jobs` takes `DB_REMOVE` of a number: `copy_cancel`, `ERROR_NOT_SUPPORTED` if it is too late. It doesn't wait for the cleaning up; the job stays until the call ends, and removing it again is `OK`. Any program may, as with removing `/proc/12`.
- `resolver_changed` when a job appears or disappears, if 7.5c1 is done, so that a file manager can subscribe to `jobs`. Not for `done`: who shows a bar reads it a few times a second.
- `process_replace` (7.8e2), if it is there: the copies of its other threads are cancelled, as at an end.
- `pc-link` (7.8e5) gets its jobs in the same way, if that is built. Kshell has no folder: 4.3e calls `files_copy` with a `CopyProgress` of its own, for its bar and Ctrl-C.

## Tests

`test/kernel/process-copy.c`, on both, with programs:

- Copies and moves a file and a folder, `/tmp` to a card and back; each error reaches the program; bad addresses; paths of 1,023 and 1,024 bytes.
- Another program reads the job: all its keys, `done` going up, gone at the end; opened before the end: `ERROR_GONE`. A move within `/tmp`: no job.
- Another program removes the job: `ERROR_CANCELLED`, nothing left at `to`, the original whole. Twice; a number that doesn't exist; another change.
- The program is stopped, or its folder removed, in the middle of a copy: it ends in less than 200 ms with a file, and nothing is left. A second copy of it in another thread too, if 7.8d2 is done.
- A slow card: use the one in memory, with a delay for each write.
- 4 programs that copy, cancel and end each other, 1,000 rounds; no leaks; `make test-threads`.

## Documents

`calls.md`; `process.md`: "`jobs`"; `copy.md`: from a program. The calls leave `modules/kernel/copy.md`. Code maps of `process.md` and `copy.md`.
