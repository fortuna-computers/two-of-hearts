# Waiting, saving and locks (7.8b5)

Goal: `res_wait`, `res_flush`, `res_lock`, `res_unlock`. After 7.8b3 and 7.8b4.

Decisions: DECISIONS "Every resource has a mutex", `modules/kernel/resolver.md` "The calls of programs", "The small choices of the database calls" (a lock belongs to a thread), "The plan of streams and blocks (7.5b)", "Only `res_flush` gives the bad line of a save".

## Calls (`kernel/process/calls-resources.c`)

- **`res_wait`**: the `Wait` array copied in, 0 to 64, each handle held, `stream_wait`, `ready` copied out. A block or database in it: `ERROR_WRONG_TYPE`. Closing one of the handles in another thread ends the wait with `ERROR_GONE`: the thread keeps the whole list as "waiting on" (7.8b1 had one). With 0 it only sleeps, so `CALL_SLEEP` goes, and its number isn't used again; `sleep_ms` of the test programs becomes `res_wait(NULL, 0, ms)`.
- **`res_flush`**: `stream_flush`, `block_flush` or `db_flush`, by type. `bad_line` as 7.5c3 gives it, 0 before that.
- **`res_lock`**: below.

## Locks (`kernel/process/locks.c`, `.h`)

A lock is of the resource, not of the handle: two programs that opened the same file meet at the same one. The same thing at the same time is one `OpenResource` (`places.c` counts its `opens`), so that pointer identifies it. New, for each type: `OpenResource *stream_resource(Stream *)`, `block_resource`, `database_resource`.

- A list of locks that somebody holds or waits for: `OpenResource *`, the holder (process and thread), who waits, in order, and `died`. An entry exists while it is held, waited for, or `died` is to be told. With one lock for the list, which isn't held during any call to the resolver.
- The entry keeps the thing open by a user of the holder's `Shared`, so its address can't be used again. A `died` that nobody is there to hear is forgotten when the last handle closes: the holder's `Shared` can't keep it, so the entry goes when nobody waits.
- Waiting: as `waits` does, with a time limit, 0 for only trying: `ERROR_TIME_LIMIT`. First come, first served. Stopped: leaves the list.
- Taking what the same thread holds: `ERROR_BAD_REQUEST`; unlocking what it doesn't: the same.
- A thread that ends normally, or a program that finishes, with locks held: released, and it counts as died, since nobody said that the data was whole. `*last_holder_died` is true for the next one only.
- Closing the handle doesn't unlock. Deadlocks aren't looked for; kshell will show who holds what (4.3i).
- `process_locks_released(process, thread)`, called at the end of each thread and program, before its handles close.

## Tests

`test/kernel/process-waiting.c`, `process-locks.c`, on both:

- Three streams, the second gets something; room to write; 64 and 65; a limit; only sleeping; closed, stopped and gone while waiting.
- Two programs count in a shared block, 100,000 times, with the lock: nothing lost. Without: something is (not a check, only in the log).
- The holder crashes, finishes, is stopped: the next is told, the one after not.
- Order of five that wait; one gives up; trying with 0; the same file by two paths (a link) is the same lock; two files aren't.
- 4 threads and 3 resources, 10,000 rounds; `make test-threads`.

## Documents

`calls.md`; `process.md`: waiting, locks. Code map.
