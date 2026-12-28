# Settings of kernel modules, and the time zone (7.10c)

Goal: `kernel/settings.h`, with which modules read and save their part of `/settings/system`; `system` is the first, for the time zone. After 7.10a and 7.9b.

Decisions: `modules/kernel/settings.md` "Kernel modules use seven functions of `settings`", "The plan of `settings`"; DECISIONS "A module saves a setting after 2 seconds without changes", "A direct change in `/settings/system` counts at the next start"; `modules/kernel/system.md` "The time zone is only in `/settings/system`".

## Interface (`kernel/settings.h`)

```c
/* From an init. ready is called once at the start, when the settings can be read: the card is
 * mounted, or there is none. In no order among the modules. */
void settings_register(void (*ready)(void));

/* A value of /settings/system, such as "audio/volume", or `otherwise` if it is missing, of another
 * type, or too long for size. From ready on. */
int64_t settings_int(const char *key, int64_t otherwise);
bool settings_bool(const char *key, bool otherwise);
void settings_text(const char *key, char *to, size_t size, const char *otherwise);

/* Return at once. Saved after 2 seconds without another change of this key; errors go to the log.
 * From ready on, with any lock held. */
void settings_save_int(const char *key, int64_t value);
void settings_save_bool(const char *key, bool value);
void settings_save_text(const char *key, const char *value);

/* For the kernel: after fs_start, and before fs_stop. */
void settings_start(void);
void settings_stop(void);
```

Any of the six before `settings_start`, or `settings_register` after it: kernel crash, with the key.

## How (`kernel/settings/modules.c`)

- `settings_start`: opens `/settings/system` to write and keeps it open, so that the file isn't read for each key; creates the thread `settings`; calls each `ready`, in the thread of the start. `kernel/start.c` calls it after `fs_start`, which mounts the cards that are in before it returns (`follow_cards`, `kernel/fs/fs.c:713`), and `drivers_start` waits for the drivers' start, where the card is found (`platform/nano/sd.c`, `start`).
- **Waiting saves**: a list with the key, a copy of the value and when it is due, under a lock of its own, held only to look at the list, never during a save. The same key again replaces the value and starts the 2 seconds again. The reads look there first, so a module reads what it has just saved.
- **The thread** sleeps until the next is due, and saves all that are due in one flush. It leaves out a value equal to the present one. A part that doesn't exist (`audio`) is created with `db_set_empty`. An error: one line, `settings: audio/volume not saved: no card to save the settings on`, then `db_undo`, and it is forgotten.
- Taking the values out of the list and saving them is done with a second lock, `saving`, which `settings_stop` takes too: so a stop waits for a save that is running.
- **`settings_stop`** saves at once all that waits, due or not. In `kernel_stop` and `kernel_restart` (`kernel/stop.c`), after `programs_stop` and before `fs_stop`. Without `settings_start` it does nothing. A later save is ignored.
- No memory for an entry: a line in the log.

## The time zone (`kernel/system.c`)

- `rom/settings/system`:

```toml
# The settings of the kernel. To change one, change it in /settings/system.

[system]
# The difference from UTC, such as "-03:00" in Brazil. There is no summer time.
time_zone = "+00:00"
```

- `ready`: creates a thread that opens `/settings/system`, subscribes to `system/time_zone`, and at each message reads it and calls `clock_set_zone`. The zone is also set once in `ready` itself, so that the first files have the right date; the thread subscribes before it reads for the first time, so no change is lost.
- `+HH:MM` or `-HH:MM`, from `-12:00` to `+14:00`, minutes to 59. Anything else: a line in the log and UTC.
- The part `system` gets the value `time_zone`, in minutes, read-only.

## Tests

- `test/kernel/settings-modules.c`, both, with a card: each read with a value, missing, of another type, a text that just fits and just doesn't; `ready` once, with the card and without.
  - Twenty saves in a second: one write (count them through a subscriber or the file's date), some 2 s after the last. Two keys. Read before it was saved. A part that didn't exist.
  - `settings_stop` right after a save: on the card. No card: the line in the log, and the next save with a card works.
  - 4 threads that save while the thread saves; also in `make test-threads`.
- `test/kernel/system-time-zone.c`: the default; set and flush, and `clock_minutes_east` changes (wait for it, no fixed sleep); `unset`; bad texts and the limits; a file on a card has the local time.
- `test/pc/restart.c`: a save and a restart at once: the value is there afterwards.
- `test/pc/misuse.c`: the crashes.

`make test-all`.

## Documents

`doc/internals/settings.md`: for modules, with an example. `doc/user/settings.md`: the time zone. `clock.md`, `system.md`: who sets the zone. `kernel.h`'s page: the order of the stop. Code maps of `settings.md` and `system.md`. `STATUS.md`: `settings` is done, and `audio`, `net` and `windows` can use it.
