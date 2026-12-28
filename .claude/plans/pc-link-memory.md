# `pc-link` uses less memory (3.9)

Goal: the memory of a request (8.3 KB) is taken when it arrives and freed after its answer, instead of 32 kept from the start (265 KB).

Decisions: DECISIONS "Memory limits belong to the platform (7.27, 3.9)", and `modules/kernel/pc-link.md` "The memory of a request (3.9)".

Not here: the connection (75 KB), the five stacks (80 KB) and where the limits are written (7.27). The protocol's version stays 1: only one more error can come.

## Steps

1. `kernel/pc-link/requests.[ch]`:
   - `Place` becomes `Request`, with a `next`; `places` becomes `first`, a list in order of arrival (keep a `last`, or walk to the end: at most 32). The state `FREE`, `order` and `last_order` go away.
   - Only the thread of the link adds and removes, with `requests_lock`; so it may walk the list without the lock, as `requests_send` does now, but reads `state` with it. The four threads walk it with the lock, and touch nothing of a request after they set `FINISHED`.
   - `Error requests_add(...)` instead of `bool`: `ERROR_BAD_REQUEST` when `REQUESTS_MAX` are open, `ERROR_NO_MEMORY` when `mem_alloc` gives NULL. Allocate and copy before taking the lock.
   - `requests_send`: a finished one is taken out of the list and freed after `send` accepted it, or at once if it is of another connection. Take `next` before freeing. `requests_forget`: takes out and frees the ones that wait. `mem_free` outside the lock.
   - `requests_open` counts the list. `requests_init` allocates nothing any more; correct its comment, and that of `pc_link_init` in `pc-link.h` ("takes all the memory": now only the connection's).
2. `kernel/pc-link/pc-link.c`: `refuse(message, error)` sends the error of `requests_add`. If it has no room, the message waits where it is, as now, and the next turn tries `requests_add` again.
3. If `test/small/budget.txt` exists (7.27b): `make test-small`, then lower the number to what it now measures plus 10%. If it doesn't, nothing: 7.27b measures with this change in.

If 7.27a came first, `THREADS` and `STACK` of `requests.c` are in `platform_limits.h`. `REQUESTS_MAX` stays in `requests.h`: the PC's tool uses it too.

`send_answer` only copies the answer into the connection, and the packets go out later in the same loop (`run_link`), so the memory is free before the PC sees the answer. Tests that compare `mem_free_size()` exactly (`test/nano/program.c`) depend on it: they run inside a request of their own, whose memory doesn't change meanwhile.

## Tests

`test/pc/pc-link.c`:
- `mem_free_size()` is equal before and after `test_many_at_once`, `test_all_places_taken` (32 open, one refused with `ERROR_BAD_REQUEST`) and `test_next_pc` (four that run and one that waits when the PC leaves). Compare when the value `requests` is 0.
- While one action waits (`fake wait`), exactly one request's memory is taken: more than 8 KB and less than 9.
- New, memory full: take all but 4 KB with one `mem_alloc`. A request gets `ERROR_NO_MEMORY` with nothing after it, and the connection stays open. Free it: the next request is answered.
- New, the same while an action waits: it still gets its whole answer with the memory full.

Then `make test`, `make test-memory` (finds use after free), `make test-threads`, and `make nano-test`. On the Nano, note the free PSRAM of kshell's `heap` (`scripts/pc-link.py --nano kshell heap`) before and after the change: about 265 KB more. Also compare the time of 1,000 requests with 32 open, before and after; the earlier numbers are in the module file.

## Documents

- `doc/internals/pc-link.md`: "Requests", a row `ERROR_NO_MEMORY` in the table of answers with nothing after `error`; "The module", the line "All the memory, about 350 KB, is taken at the start"; `pc_link_init`.
- `.claude/modules/kernel/pc-link.md`: the two measurements.

## Open

Nothing.
