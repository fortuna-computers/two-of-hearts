# resolver

Finds what a path points to: the first step of everything that is opened by path. Task 7.4. Its design: `design.md` "The resource path resolver", with the general decisions named there.

## The new design

In progress since 2026-12-28 (Andre): `resolver` and `view` become one module, `resolver` (DECISIONS "`resolver` and `view` are one module"). What is built, and the rest of this file, is still the design of 2026-12-27. The calls of programs in `view.md` stay; that file joins this one when the design is finished.

Settled:

- **Which thing a call is about**: the module's `open` callback gets the path inside the module (`settings` for `/dev/audio/settings`) and gives back a pointer to the resource that is there (Decisions, "`open` gives a pointer").
- **Each resource has its own callbacks**: `/dev/audio` and `/dev/audio/settings` are two resources of `audio`, each a struct with its type and its functions, so a function never asks which one it is about. What a program opened (`db`) points to the resource; two programs that open the same one have a `db` each, with their own changes not flushed, and both point to the same resource (Decisions, "Each resource has its own callbacks").

- **A database of a module has three callbacks** (Decisions, "A database has `list`, `get` and `update`"). The resolver makes every call of programs, and the TOML text, from them. Without `update` it is read-only; a folder can have only `list`:

```c
Error (*list)(Resource *resource, const char *inside, Names *names);   /* names_add for each key; "": the whole database */
Error (*get)(Resource *resource, const char *key, DbValue *value);
Error (*update)(Resource *resource, const DbChange *changes);          /* at a flush: takes all or refuses all; ends with { 0 } */
```

- **A stream of a module has `read` and `write`, which never wait** (Decisions, "Modules never wait"). They do what is possible now; the resolver puts the program to sleep, with its time limit, and tries again when the module calls `resolver_ready`:

```c
Error (*read)(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got);
Error (*write)(Resource *resource, const void *from, size_t size, size_t *written);
void resolver_ready(Resource *resource);     /* the module calls it: something to read, or room to write */
```

- **Threads take turns in the resolver** (Decisions, "The resolver makes threads take turns"): for each resource, one `read` at a time, one `write` at a time and one `update` at a time. A `read` and a `write` can run together, and the callbacks run in the thread of whoever called. A module still needs its own lock for what its own threads use too.

- **Events, such as keys, are kept by the module** (Decisions, "A module keeps its own events"), in memory of its own with its own limit, and its `read` gives them. A `Queue`, from the kernel utilities (DECISIONS "Kernel utilities"), does it for the modules that want it; it knows nothing of the resolver. So all streams of modules are of one kind.

- **The resolver keeps a position for each open stream** and gives it to `read`, which moves it forward (Decisions, "The resolver keeps the position of each reader"). It starts at 0 and the module says what it counts: lines in `/dev/log`, bytes in a file. A keyboard or a connection ignores it.

- **A file gives only the callbacks of a block** (Decisions, "A file is a block, and the resolver makes the rest"). The resolver makes the stream from them, with the position it keeps, and the database, by reading the whole file and, at a flush, writing a new one that takes the place of the old:

```c
Error (*read_at)(Resource *resource, uint64_t position, void *to, size_t size, size_t *got);
Error (*write_at)(Resource *resource, uint64_t position, const void *from, size_t size, size_t *written);
Error (*size)(Resource *resource, uint64_t *size);
Error (*resize)(Resource *resource, uint64_t size);
Error (*flush)(Resource *resource);
```

- **There are no volumes** (Decisions, "No volumes: each card is an instance of fs"). Each card is one instance of fs, attached to a path of its own (`/sd`, `/sd2`), and gives the resolver's callbacks directly. So do `ramdisk` for `/tmp` and `rom` for `/rom`.

- **`list` can give the details of each name** (Decisions, "`list` gives the details too"): fs has them from the same pass over the folder; a database such as the settings of `audio` passes `NULL`, and the resolver uses `get` for the values:

```c
typedef struct {
    ResourceType type;              /* folder, file, link, stream... */
    uint64_t size;
    int64_t changed;                /* date and time */
    bool executable, read_only;
} Details;

Error names_add(Names *names, const char *name, const Details *details);
```

- **A value that changes by itself**, such as the volume with its key on the keyboard: the module calls `resolver_changed`, and the resolver tells those who subscribed (`db_subscribe`, in `view.md`; Decisions, "Programs subscribe to changes"). It isn't needed after an `update`:

```c
void resolver_changed(Resource *resource, const char *key);
```

- **The type is a text** (DECISIONS "A new device needs no change in the resolver"). A few known types have a place of their own, such as `process` in `/proc`; any other goes under `/dev` with its own name, so `audio` is `/dev/audio`. Everything registers this way, also what isn't a device:

```c
/* inside: the path after that of the module; "" is its own folder. */
typedef Error OpenCall(void *instance, const char *inside, unsigned how, Resource **resource);

Place *resolver_add(const char *type, OpenCall *open, void *instance);
void resolver_mount(Place *device, OpenCall *open, void *instance);
void resolver_remove(Place *place);        /* the device, and what is mounted from it */
```

- **A module registers with only its `open`** (Decisions, "Only `open` is registered"); all other callbacks, with an optional `close`, are in each resource.
- **The files of a device** (Decisions, "`resolver_mount` puts the files of a device beside `/dev`"): `resolver_mount` puts those of `/dev/sd2` in `/sd2`, and those of `/dev/usb` in `/usb`, so no module sees a path or a number.

- **A second device of a type gets the next number**: `/dev/thermometer`, then `/dev/thermometer2`. The resolver chooses it, and the module doesn't know its own path (Andre).
- **Modules start by themselves**, with `MODULE(thermometer_init)` in their own file (DECISIONS "A module announces itself with `MODULE`"). An `init` only registers.

- **A device that goes away while in use** (Decisions, "`resolver_remove` waits until nobody uses the device"): `resolver_remove` takes its paths out of the tree, makes new calls give `ERROR_GONE`, wakes those waiting with the same error, waits for the callbacks still running, and calls the `close` of each open resource. After it returns, no function of the module is called for that device, and its memory can be freed. Programs keep what they opened, which gives `ERROR_GONE` until they close it. Never called with a lock held that a callback takes.

- **For whoever writes a module** (Decisions, "The small choices of the new design"):
  - The same thing gives the same pointer: two programs that open `song.mp3` get the same `Resource`. The resolver counts them and calls `close` when the last one closes. Turns depend on it.
  - `read` with nothing to give now, and `write` without room, return `ERROR_NOTHING_NOW`, and the resolver waits.
  - A reader of `/dev/log` that fell behind gets `ERROR_STREAM_LOST` once, and its position moves to the oldest line that still exists.
  - A link is a resource of type `RESOURCE_LINK`, and `target` says where it leads. `map` is for what is already in memory, such as the screen; a file is read into memory by the resolver.
  - The resolver holds none of its own locks during a callback. `resolver_ready` and `resolver_changed` only take note and wake, so a module may call them with its lock held. What arrives between a `read` and the sleep isn't lost: the resolver counts the calls to `resolver_ready`, and reads again if the count changed.
  - Any number of `list` and `get` can run at the same time.

```c
Error (*target)(Resource *resource, char *path, size_t size);
Error (*map)(Resource *resource, void **memory);
void (*close)(Resource *resource);
```

- **Inside the resolver**: the known types are `process`, `settings`, `net`, `share`, `tmp` and `rom`, each directly under `/` (`process` as `/proc`). A new device gets the lowest free number. `OPEN_END` asks for the size and writes there, in the same turn. The code is in `kernel/resolver/`, one file each for paths, streams, blocks, databases, TOML and JSON; the last two don't know that resources exist.
- **Around it**: what each program has open stays in `process`; the resolver doesn't know what a program is. The order of the drivers comes from what each one `uses`, not from the order of the list; today `sd` must come before `c6`, because of the SDMMC controller, and only the list says so. `Resource` is what is at a path; what a program has open, in `res_wait` and `res_lock`, is a `Handle`.

- **What `update` gets** (Decisions, "`DbChange`"), in the order in which the program made the changes:

```c
typedef enum { DB_SET = 1, DB_REMOVE, DB_MOVE } DbAction;

typedef struct {
    DbAction action;          /* 0 ends the list */
    const char *key;
    DbValue value;            /* DB_SET: the new value; DB_LIST or DB_OBJECT: an empty one */
    Resource *to;             /* DB_MOVE: the folder it goes to, maybe the same one */
    const char *new_key;      /* DB_MOVE: its new name */
    bool replace;             /* DB_MOVE: may take the place of another */
} DbChange;
```

  A module gets a `DB_MOVE` only when both folders are its own and of the same instance, such as one card. Any other move is a copy and a removal (`view.md`, `db_move`).

For the plan: the file that a save of a database writes takes the marks (executable, read-only) of the old one; what fs uses inside, between its common code and the FAT code or the emulator's PC folder, now that there is no `Volume`; the clock and time zone, now in `volume.h`; the code that fs and `ramdisk` would both write, such as reading the changes of `update` (kernel utilities); how fs gets the `Place` of the card, which `storage` registered.

## Code map

| File | What it has |
|---|---|
| `kernel/resolver.h`, `kernel/resolver.c` | All of the module: the registered paths and its own folders, cleaning a path, the walk, links, the part with its list and action |
| `kernel/view.h` | `Row` and `Found`, which it uses (`view.md`) |
| `test/kernel/resolver.c` | Tables of the test's own and links in `ramdisk`; several threads |
| `test/pc/misuse.c`, `crashes.sh` | Each mistake that is a kernel crash |

What it does: `doc/internals/resolver.md`.

## Decisions

- **2026-12-27, The interface of `resolver`, and what it needs of `view` (7.4).** (Andre approved each call.)
  - `resolver_add(path, row)`, `resolver_remove(path)` for the modules; `resolver_find(path, &found)` for `process`, `pc-link` and kshell. A mistake in `resolver_add` is a kernel crash, so it returns nothing.
  - What is registered stays in memory for ever. Why: a card can be pulled out just after its path was found, and nobody then uses freed memory. The cost: what comes and goes, such as programs, is inside a folder with `find`, not registered one by one.
  - Links are always followed, also as the last name. Why: removing or renaming a link is done in the folder that has it.
  - The answer is in memory of the caller, about 1 KB, and no lock is held while a module or a card is asked. Why: threads; a slow card doesn't stop the others. Rejected: asking for that memory on each call, which is slower and can fail.
  - `find`, the callback of a folder that changes, gets the folder's number and one name. A link is a row of type `ROW_LINK`, with its target in `found->inside`.
- **2026-12-27, The small choices (7.4).** (Claude's picks, Andre agreed.)
  - The rows are called `Row`, not `Key`: kshell has `KEY_ENTER` and the others for the keyboard.
  - `fs.h` gets `fs_name`. Why: `volume_info` also gives the name, but may first count the free space of the card, and `/sd` would appear late.
  - `show resolver` shows each path with the type of what is there, not with its module: `resolver_add` doesn't receive it, and the path nearly always tells.
  - An action, `do resolver find PATH`. Why: until `process` exists nothing else can try the resolver from outside.
  - A path that doesn't begin with `/` is "bad name": the current folder belongs to the POSIX library.
  - At most 64 registered paths; about 20 are planned.
  - A path that leads to a value, such as `/dev/keyboard/settings/repeat_ms`, is found as anything else, and opening it is refused by who opens.
  - `/` and `/dev` can't be listed until 7.5a, which defines the callback that lists.

- **2026-12-28, Choices made while building it (7.4).** (Claude's.)
  - A path registered where a folder of the resolver was left hides that folder. Why: the folders stay for ever, so the alternative was a crash for a path that is free.
  - At most 64 folders of its own, as with the paths.
  - A path is too long as soon as it passes 1,023 bytes while it is cleaned, also if a later `..` would shorten it. Why: one buffer, and the same rule for the path given and for one that a link makes.
  - A link in a table, and a `find` that says `OK` and gives nothing, crash the kernel with the path. Why: both are mistakes of a module.
  - The action `find` doesn't show an item that is 0, nor the numbers of the resolver's own folders.

- **2026-12-28, `open` gives a pointer (7.4, 7.5).** (Andre.) The other callbacks get it back. Why: the path is understood once, in one function, and a file isn't searched on the card again at each read. What it points to must stay valid until the module's `close`, also if the thing itself is gone, such as a program that ended: the callbacks then answer with an error. Replaces "A callback is told which item by a number, never a pointer" (DECISIONS "A module registers a table of its keys, with callbacks"), from when modules weren't told of opens and closes. Rejected: a number chosen by the module (Claude's pick); the path in every call.

- **2026-12-28, Each resource has its own callbacks (7.4, 7.5).** (Andre: a path is a resource, and what is open already points to it.) Why: no number or name to say which one, and each function knows only its own resource. The cost: a struct for each resource. Rejected: one set of callbacks for the whole module, which looks at each call for the resource it is about (Claude's first proposal).

- **2026-12-28, A database has `list`, `get` and `update` (7.4, 7.5).** (Andre; he chose the name `update`, which replaces `change`.) Why: a module writes three functions, and the resolver makes the rest from them. The cost: values read one after the other can be from slightly different moments, and without a table of rows only the module knows which keys are read-only and of what type, so that error comes from the flush, not from the call that sets the value. Rejected: one function that gives all the values at once (reading one key would work out all of them).

- **2026-12-28, Modules never wait (7.4, 7.5).** (Andre.) The resolver does the sleeping, for every stream. Why: time limits, `res_wait` on several resources and a program stopped while it waits are written once. The cost: a module that forgets `resolver_ready` leaves programs asleep until their time limit. Rejected: a `read` that waits inside the module, with a time limit (no good way to wait for two modules at once).

- **2026-12-28, The resolver makes threads take turns (7.4, 7.5).** (Andre.) The second thread that writes to a resource waits until the first one's piece is all in; the same for two reads and two flushes. Why: "A write to a stream is one piece" (`view.md`) needs it, and it is written once, so a new module can't forget it. The cost: a slow write holds up the others on that resource, each until its time limit. Rejected: each module doing it.

- **2026-12-28, A module keeps its own events (7.4, 7.5).** (Andre.) Why: only the module knows what to do when there are too many: drop the oldest, refuse, join two mouse movements into one; and the memory of the resolver can't grow because of a module. It also leaves one kind of stream. The cost: a few more lines in each module with events. Replaces, in DECISIONS "Whoever owns the data answers for it", the events kept in `view`. Rejected: `resolver_send`, with a queue of fixed size in the resolver (Claude's pick).

- **2026-12-28, The resolver keeps the position of each reader (7.4, 7.5).** (Andre.) Why: in `/dev/log` every reader gets every line, and in a file each program is at its own place; the resolver already knows who has the stream open, so it is written once, and `resolver_ready` is called once for all the readers. The cost: a parameter that many modules ignore. Rejected: the module keeps a list of its readers, or gives each one a resource of its own.

- **2026-12-28, A file is a block, and the resolver makes the rest (7.4, 7.5).** (Andre.) Why: whoever can read and write any part of a file has all that a stream and a database need, so fs, `ramdisk` and `rom` know nothing of those, and TOML and JSON are in one place. The functions of `kernel/volume.h` are already almost these. The cost: none of the three can do a stream faster in its own way. Rejected: stream callbacks for files too, the same code three times.

- **2026-12-28, No volumes: each card is an instance of fs (7.1-7.4).** (Andre.) `Volume`, the interface of all file systems, goes away, and a card registers with the resolver like any device. Why: a volume was the same idea as the resolver, a list of functions that each module fills in, so there were two languages for one job. The cost: fs, `ramdisk`, `rom`, the emulator's PC folder and their tests, all built, change. Replaces "The interface of all file systems is `Volume`" (`fs.md`). Rejected: a module `files` between the resolver and the three (Claude's first pick); one shared list of callbacks above the volumes (his second).

- **2026-12-28, `list` gives the details too (7.4, 7.5).** (Andre.) Why: on a FAT card the name, size and date of a file are together, so one pass gives everything; asking for each file would search the folder again each time, and `ls -l` or a file manager would be very slow in a big folder. The cost: a parameter that settings don't use, and about 1 MB while a folder of 10,000 files is listed (estimated). Replaces, in DECISIONS "A module registers a table of its keys, with callbacks", the listing of files one name at a time. Rejected: only names.

- **2026-12-28, Programs subscribe to changes (7.4, 7.5a).** (Andre asked for a subscription; the stream is Claude's proposal, which he agreed to.) `db_subscribe` gives a stream, which holds one message at most: "something changed". Why: a program waits only for streams, so `res_wait` needs no kind of wait for changes, no key and no number of the last change seen; a change before the program looks isn't lost, since the message stays there; and several quick changes wake it once. The cost: a call that a module can forget. Replaces `WAIT_CHANGE` and "The program keeps the last change it saw" (`view.md`). Rejected: programs polling (Claude's pick just before); a function of the program that the kernel calls, as Unix's signals (it would run while the program is in the middle of something else).

- **2026-12-28, `resolver_mount` puts the files of a device beside `/dev` (7.4).** (Andre: `/sd` is the mountpoint of `/dev/sd`; the call is Claude's proposal, which he agreed to.) The path is the device's, without `/dev`. Why: the files of a card always have its number, and a new kind of storage needs no change in the resolver. The cost: a function only for what has files. Rejected: a module asking for a number (Claude's proposal; a module doesn't know its own path).

- **2026-12-28, Only `open` is registered (7.4).** (Andre.) Why: each resource brings its own functions, so saying which resource is at a path is all that is left for the module. The cost: a second function that isn't about a resource would change `resolver_add` for all. Rejected: a struct of callbacks with a single member.

- **2026-12-28, `resolver_remove` waits until nobody uses the device (7.4).** (Andre.) Why: a module can free its memory right after, with no state of "half gone". It is short because modules never wait. The cost: a module that calls it holding a lock that its callbacks take freezes. Rejected: returning at once and telling the module later.

- **2026-12-28, The small choices of the new design (7.4, 7.5).** (Claude's picks, Andre agreed.) In "The new design": from "For whoever writes a module" to "Around it".

- **2026-12-28, `DbChange` (7.4, 7.5a).** (Andre.) One struct for the three kinds of change. Why: the list keeps the order in which the program made them, and no module deals with a folder that isn't its own. The cost: three fields only for moves. Rejected: a list for each kind.

## Open design questions

- Links that the kernel registers, such as `/bin`: a known path that isn't a module's. For the POSIX layer.
