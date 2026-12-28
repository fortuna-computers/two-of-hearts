# Hearing of changes in a database (7.5c1)

Goal: `db_subscribe` for programs and `resolver_changed` for modules. After 7.5a6 and 7.5b1. Files created and closed in a folder are 7.5c2.

Decisions: `modules/kernel/resolver.md` "Programs subscribe to changes", "The plan of databases with streams (7.5c)"; DECISIONS "Waiting for a change in a database".

## Interface

In `kernel/database.h` and `kernel/resolver.h`:

```c
/* A stream with one message, which is empty, when this key or anything inside it changed. "": all. */
Error db_subscribe(Database *db, const char *key, Stream **changes);

/* A value changed by itself. Not after an `update`. key "": anything. May be called with the
 * module's lock held; not from interrupts. Nobody needs to have the resource open. */
void resolver_changed(Resource *resource, const char *key);
```

## How (`kernel/resolver/subscriptions.h`, `.c`)

- A subscription: its own `Resource` of type `RESOURCE_STREAM`, first in the struct; the `Resource` of the database (only compared); its copy of the key; a flag `changed`. All are in one list with a lock of its own. Under it only the lock of the waits is taken, by `resolver_ready`.
- `read` gives an empty message (`OK`, 0 bytes) and clears `changed`, or says `ERROR_NOTHING_NOW`. With `to` NULL it leaves the flag. No `write`.
- Its `OpenResource` belongs to the same `Place` as the database's, so `resolver_remove` does all that is needed: `ERROR_GONE`, the wakes, `close`. A new function in `places.h` does it: `Error places_open_beside(OpenResource *beside, Resource *resource, OpenResource **open)`, `ERROR_GONE` if the device went away. `close` takes the subscription out of the list and frees it. It runs with the turn of the `Place` held, so it must not close the database.
- `stream.c` gets a way to make a `Stream` from an `OpenResource`. The `Stream` also keeps a user of the `Database` (the count that `Keys` uses, 7.5a4) and gives it back in `stream_close`, after `resolver_close`. So a subscription goes on after `db_close`, and the pointer that is compared stays valid.
- Which keys touch which: one is the other, or is above it, compared part by part (`players/1` isn't above `players/10`). A removal, a move or an addition in a list changes the positions after it, so the list itself counts as changed.
- After an `update` that worked, the resolver goes through its `DbChange`s: `key`; for `DB_MOVE` also `new_key`, in the resource `to`; `DB_COMMENT` as a value. Write it as one function, `subscriptions_tell(Resource *, const DbChange *)`, called wherever `update` is called: the flush, both halves of a move between databases (7.5a4), and the text of 7.5c3 and 7.5c4. For a file, the resource is its `FileDatabase`.

## Rules

- The key doesn't have to exist. A badly formed one: `ERROR_BAD_REQUEST`.
- It is about what was flushed: changes in the overlay tell nobody. Who flushed hears it too. Setting the same value again counts as a change.
- A flush that fails tells nobody. A move between two databases whose second half fails tells those of `to`.
- A new subscription begins without a message.
- A stream, a block: they have no `Database`, so nothing to check. A read-only database can be subscribed to.
- A renamed file keeps its subscriptions.
- `resolver_changed` with a key that is badly formed: kernel crash, with the key.

## Tests

`test/kernel/subscriptions.c`, on both, with the module of the test of 7.5a3, a file in `/tmp` and a folder:

- The key itself, inside it, above it, beside it, `1` and `10`, `""`, `~1` in a name, a key that appears later, positions of a list.
- Three flushes, one message. A change between subscribing and reading, and between reading and the next wait: not lost.
- A flush refused; `db_undo`; one's own flush; by another `Database` of the same file, by another path.
- `resolver_changed` from a thread of the module that holds its lock; without anybody subscribed or open.
- `stream_wait` on two subscriptions and an ordinary stream. Read with limits 0 and `FOREVER`.
- A rename and a move between two folders of `/tmp`: both hear.
- After `db_close` it goes on; the device goes away while a thread waits; writing to it: `ERROR_FILE_READ_ONLY`, `ERROR_NOT_SUPPORTED` if opened so (what `stream_write` says already).
- 4 threads that flush and 4 that wait and then read the value: each ends with the last value. No leaks after 100 rounds, in either order of closing. Also in `make test-threads`.
- `test/pc/misuse.c`: the bad key.

## Documents

`doc/internals/database.md`: subscribing. `doc/internals/resolver.md`: `resolver_changed`, with an example. Code map.
