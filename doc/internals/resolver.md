# resolver.h

Finds what is at a path, whichever module has it (`kernel/resolver.h`). A module registers with only the
type of what it has, and a function that opens what is inside; the resolver chooses the path. What the
module gives are [resources](#resource), each with its own functions.

Built so far, for the kernel: registering, finding, opening, reading and changing
[databases and folders](database.md#who-sees-a-change) by path, [streams](stream.md) and [blocks](block.md) of
modules, files as [any of the three](database.md#files), and databases [as text](database.md#as-text). Programs don't have these calls yet, so none reaches anything by path.

- [Writing a module](#writing-a-module)
- [An open that takes long](#an-open-that-takes-long)
- [Which path it gets](#which-path-it-gets)
- [How a path is read](#how-a-path-is-read)
- [Links](#links)
- [Threads](#threads)
- [A device that goes away](#a-device-that-goes-away)
- [Looking and commanding](#looking-and-commanding)
- [For modules](#for-modules)
- [For the kernel](#for-the-kernel)

## Writing a module

```c fragment
static Resource settings = {
    .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting,
};
static Resource events = { .type = RESOURCE_STREAM, .read = read_events };

static Error open_thermometer(void *instance, const char *inside, unsigned how,
                              Resource **resource)
{
    if (strcmp(inside, "settings") == 0)
        *resource = &settings;
    else if (strcmp(inside, "events") == 0)
        *resource = &events;
    else
        return ERROR_FILE_NOT_FOUND;
    return OK;
}

static void thermometer_init(void)
{
    resolver_add("thermometer", open_thermometer, NULL);
}

MODULE(thermometer_init);
```

`/dev/thermometer/settings` is then found, and nothing else in the kernel names this module.

[`MODULE`](#module) (`kernel/module.h`) announces the function that starts it. The kernel calls those of
all modules before the drivers start, in any order, so they only register, and never use another module.

## An open that takes long

`open` never waits. What takes long, such as a connection, gives its resource at once, and says with `opened`
whether it is ready. `stream_open` and `db_open` ask it before anything else, and wait, up to their time limit:

```c fragment
typedef struct {
    Resource resource; /* first */
    Error state;       /* ERROR_NOTHING_NOW, then OK or why it failed */
} Connection;

static Error connection_opened(Resource *resource)
{
    lock(&connections_lock);
    Error e = ((Connection *)resource)->state;
    unlock(&connections_lock);
    return e;
}

/* In the module's own thread. */
static void connection_ended_trying(Connection *c, Error result)
{
    lock(&connections_lock);
    c->state = result;
    resolver_ready(&c->resource);
    unlock(&connections_lock);
}
```

- It is asked again after each [`resolver_ready`](#resolver_ready), and for each open, also of something that others
  have open already. Several threads may ask at once.
- An error of `opened` is the error of the open. Then, or when the limit passes, the device goes away or the program
  is stopped, the resolver closes the resource: the module sees only its `close`, and only if nobody else has it.
- `list`, `get`, `read` and the others aren't called for an open that isn't ready. A wrong type is an error at
  once, without waiting.
- `block_open`, links and the action `find` don't use it.

## Which path it gets

| Type | Path |
|---|---|
| `process` | `/proc` |
| `settings`, `net`, `shared`, `tmp`, `rom` | `/settings`, `/net`... |
| any other, such as `audio` | `/dev/audio` |

A second one of the same type gets the lowest free number: `/dev/audio2`. The module doesn't know its
own path.

A device that has files, such as a card, has them beside `/dev`: those of `/dev/sd2` are in `/sd2`
([`resolver_mount`](#resolver_mount)).

What is registered now:

| Path | By |
|---|---|
| `/tmp` | [ramdisk](ramdisk.md) |
| `/rom` | [rom](rom.md) |
| `/proc` | [process](process.md#in-proc) |
| `/shared` | [ipc](ipc.md) |
| `/settings` | [settings](settings.md) |
| `/net` | [net](net.md) |
| `/dev/clock`, `/dev/power`, `/dev/random`, `/dev/null`, `/dev/log` | [system](system.md) |
| `/dev/audio`, with `data`, `midi` and `settings` inside | [audio](audio.md) |
| `/dev/keyboard` and `/dev/mouse`, each with `events` and `settings` inside | [input](input.md) |
| `/dev/bluetooth`, while there is a radio, with `nearby`, `paired` and `settings` inside | [bluetooth](bluetooth.md) |
| `/dev/i2c`, with a folder for each chip | [i2c](i2c.md) |
| `/dev/sd` to `/dev/sd4`, for each card that is in, with `data` and `settings` inside | [fs](fs.md#the-raw-card) |
| `/sd` to `/sd4`, while the card is mounted | [fs](fs.md) |

`/` and `/dev` are the resolver's own folders, and so are [three links](#links-for-ported-software) in `/`.

## How a path is read

- It begins with `/`, and has at most 1,023 bytes once it is clean.
- `//`, `.` and a `/` at the end don't count. `..` removes the name before it; at `/` it does
  nothing. This looks only at the text: `/tmp/x/../a` is `/tmp/a` even if `x` doesn't exist, and
  `/tmp/link/..` is `/tmp`, wherever the link leads.
- Capitals matter, except inside a card.

The resolver finds who has the beginning of the path, and gives all the rest to its `open` at once.

## Links

Links are always followed, also as the last name, and from one module to another. To act on a link
itself, use the folder it is in.

- A target that doesn't begin with `/` starts from the folder of the link.
- The names after the link are added to its target, and all is read again as a new path.
- At most 8 for one path: the ninth is `ERROR_FILE_TOO_MANY_LINKS`, which also ends a circle.

A module gives a link as a resource of type `RESOURCE_LINK`, if it is the last name. If there are names
after it, its `open` returns `ERROR_FILE_IS_LINK`, and the resolver looks for the link by opening the
path up to each name.

### Links for ported software

For ported software, which has these paths in it, `/` has three links from the start:

| Link | Leads to |
|---|---|
| `/bin` | `/rom/bin` |
| `/lib` | `/rom/lib` |
| `/home` | `/sd/home` |

They are there whether their targets exist or not: without a card, `/home/a` is `ERROR_FILE_NOT_FOUND`. As
everything in `/`, they can't be changed, moved or removed (`ERROR_FILE_READ_ONLY`), and no device gets their paths.

## Threads

Any number of threads may open, close, add and remove at the same time. The only lock covers the lists,
and isn't held while a module is asked, so a slow card stops nobody else.

`open` and `close` take turns: for each registered device, one at a time. The same thing gives the same
pointer, so two programs that open one file have the same `Resource`. The resolver counts them, and calls
its `close` when the last one closes it.

## A device that goes away

[`resolver_remove`](#resolver_remove) takes its paths away, waits for the functions of the module that
are running, and closes what is open. After that the module can free everything. A program that had
something open keeps it, and gets `ERROR_GONE` from each call until it closes it, even if the device comes
back.

## Looking and commanding

The [part](parts.md) `resolver` has the list `places`, in the order they were registered: the `path`, that
of its `files` if it is mounted, the `type`, and how many resources are `open`.

Its action `find` says what is at a path of up to 63 bytes, and where its links lead:

```
kshell> do resolver find /sd/songs/a.mp3
/sd/songs/a.mp3: file, at /sd/music/a.mp3
kshell> do resolver find /dev
/dev: folder
```

Its action `get` says what a [key](database.md#keys) of a database or folder has. A text is in quotes, and a list
or object is shown with its names; the key `/` is all of it:

```
kshell> do resolver get /tmp a.txt/size
12
kshell> do resolver get /tmp a.txt
object: type, size, date, executable, read_only, id, device
```

Its action `read` takes what a [stream](stream.md) has now: one message, or up to 256 bytes. It never waits,
and what it shows is gone for the other readers, unless the stream is for everyone. Of a file, or of a database
[as text](database.md#as-text), it shows the start. What isn't text is shown
as `\x1b`, and `...` ends what doesn't fit.

```
kshell> do resolver read /dev/keyboard/events
nothing now
```

## For modules

### MODULE

```c fragment
#define MODULE(init)
```

In `kernel/module.h`. `MODULE(ramdisk_init);`, in the module's own file, makes the kernel call
`ramdisk_init` once, after `resolver_init` and before the drivers start. The linker gathers these lines in
a list. On the Nano it leaves out files that nobody names, unless told not to, so `make nano` stops if a
module is missing from the list (`scripts/check-modules.sh`).

### Resource

```c fragment
typedef enum {
    RESOURCE_DATABASE,
    RESOURCE_FOLDER,
    RESOURCE_STREAM,
    RESOURCE_BLOCK,
    RESOURCE_FILE,
    RESOURCE_LINK,
    RESOURCE_GIVEN,
} ResourceType;

struct Resource {
    ResourceType type;
    /* and its functions, below */
};
```

What is at a path (`kernel/resolver/resource.h`; its values and changes are in `db-value.h`). The module fills in the functions that this one has, and
leaves the others NULL. It belongs to the module, and must stay until its `close`. To keep more about each
one, make it the first member of a larger struct.

`RESOURCE_GIVEN` is only for [ipc](ipc.md#giving-something-open): no open of the kernel takes one.

None of the functions waits for something to happen, and all may run in any thread.

| Function | Of | Does |
|---|---|---|
| `opened` | any but a block or link | whether an open has finished: `OK`, `ERROR_NOTHING_NOW` for not yet, or why it failed: [An open that takes long](#an-open-that-takes-long). Can be NULL: open at once |
| `list` | database, folder | gives each name to [`names_add`](#names_add) |
| `get` | database, folder | one value. Without it, those of a folder come from the details of `list`. The key `""` is asked of a database: `DB_LIST` if it is a list, and `ERROR_NOT_FOUND` is as good as `DB_OBJECT` |
| `get_comment` | database | the comment of a key, only of who keeps them; as [`db_memory_get_comment`](database.md#db_memory_get) |
| `update` | database, folder | takes a list of [changes](#dbchange); without it, it is read-only. One at a time for each resource |
| `read`, `write` | stream | what is possible now, or `ERROR_NOTHING_NOW`: [Writing a module with a stream](stream.md#writing-a-module-with-a-stream) |
| `read_at`, `write_at` | block, file | at this position. Fewer bytes read than asked: the end. A write takes all, or says why not. [One change at a time](block.md#who-writes-at-the-same-time) |
| `size`, `resize` | block, file | |
| `flush` | block, file, folder | returns when what was written would survive a power cut; of a folder, the changes of `update`. Without it, there is nothing to do |
| `map` | block | its memory, if it is there already, for [`block_map`](block.md#mapping). It must stay, with the same `size`, while it is open, and come from [`mapping_memory`](block.md#inside-mappingh). A file needs none: the resolver reads it into memory |
| `replace` | file | gives it all its new contents, or changes nothing: [Files that are open](folder.md#files-that-are-open). Without it, the file is read-only |
| `name` | file | its name now, without the folder, in `NAME_SIZE` bytes; `ERROR_NOT_FOUND` after it was removed |
| `details` | file, folder | fills in [`Details`](#names_add) with what it is now, as its folder tells it, also after it was [removed or renamed](folder.md#files-that-are-open). Without it, `stream_info` and the others tell only the type and the size |
| `target` | link | where it leads |
| `close` | any | the last one that had it open closed it. Can be NULL |

### DbValue

```c fragment
typedef struct {
    DbType type; /* DB_NULL, DB_BOOL, DB_INT, DB_DECIMAL, DB_TEXT, DB_LIST, DB_OBJECT */
    bool boolean;
    int64_t integer;
    double decimal;
    char *text;
    size_t text_size;
} DbValue;

Error db_value_set_text(DbValue *value, const char *text);
```

What `get` answers. Who asks gives the memory of `text` and its size. `db_value_set_text` answers with a text:
if it and its zero don't fit, it is `ERROR_BAD_REQUEST`, and `text_size` says how much they need.

### DbChange

```c fragment
typedef struct {
    DbAction action; /* DB_SET, DB_REMOVE, DB_MOVE, DB_COMMENT; 0 ends the list */
    const char *key;
    DbValue value;
    Resource *to;
    const char *new_key;
    bool replace;
} DbChange;
```

One of the changes that `update` takes, in the order in which they were made. All are checked before the
first is made.

- `DB_SET`: gives `key` the `value`. A list or object is an empty one.
- `DB_MOVE`: `key` goes to the folder `to`, of the same device, as `new_key`. `replace`: it may take the place of
  what is there.
- `DB_COMMENT`: `value.text` becomes the comment of `key`; NULL removes it. Only a module
  with `get_comment` gets it.
- A `/` or a `~` inside a name is written in another way: see [Keys](database.md#keys).

### OpenCall

```c fragment
typedef Error OpenCall(void *instance, const char *inside, unsigned how,
                       Resource **resource);
```

The function that a module registers.

- `instance`: what it gave when it registered, such as the struct of one card.
- `inside`: the path after that of the module, clean; `""` is its own folder.
- `how`: `OPEN_READ` and [the others](#resolver_open).
- `ERROR_FILE_NOT_FOUND`: nothing has that name. `ERROR_FILE_IS_LINK`: see [Links](#links).
- `OK` without a resource is a kernel crash.

### resolver_add

```c fragment
Place *resolver_add(const char *type, OpenCall *open, void *instance);
```

From now on there is something at [its path](#which-path-it-gets). `type` must stay in memory; it is at most
32 bytes, without `/`, and doesn't begin with `.`, or it is a kernel crash. NULL without memory.

### resolver_mount

```c fragment
void resolver_mount(Place *device, OpenCall *open, void *instance);
```

Puts the files of a device beside `/dev`. A kernel crash if it isn't in `/dev`, if it is mounted already, or
if there is something at that path. They go away with the device.

### resolver_remove

```c fragment
void resolver_remove(Place *place);
```

See [A device that goes away](#a-device-that-goes-away). Never inside a function of the module, nor with a
lock that one of them takes: it would wait for ever. The `Place` is no longer valid.

### resolver_new_device_number

```c fragment
uint64_t resolver_new_device_number(void);
```

A number for the `device` of [`Details`](#names_add), never given twice. A module with files takes one when it starts,
or for each card that it mounts. The module may hold its own lock.

### resolver_ready

```c fragment
void resolver_ready(Resource *resource);
```

This stream has something to read, or room to write, or [`opened`](#an-open-that-takes-long) has another answer: the threads that [wait](stream.md#waiting) for it try
again. It only wakes them, so the module may hold its own lock. Not from interrupts.

### resolver_changed

```c fragment
void resolver_changed(Resource *resource, const char *key);
```

A value of this database or folder changed by itself: those who [subscribed](database.md#hearing-of-changes) to the
key, to something inside it, or to what it is in, get a message. `""` is anything at all.

```c fragment
static void volume_key(int step) /* the keyboard has a key for it */
{
    lock(&audio_lock);
    volume += step;
    resolver_changed(&settings, "volume");
    unlock(&audio_lock);
}
```

- Not after an `update`: the resolver knows what it asked for.
- The module may hold its own lock. Not from interrupts.
- Nobody needs to have the resource open: it is only compared.
- A key that is written wrong is a kernel crash.

### names_add

```c fragment
Error names_add(Names *names, const char *name, const Details *details);
```

What `list` calls for each name. An error means that no more are wanted, and `list` returns it. `details` can be
NULL:

```c fragment
typedef struct {
    ResourceType type;
    uint64_t size;
    int64_t changed; /* microseconds since 1970, UTC */
    bool executable, read_only;
    uint64_t id;     /* with device: which file or folder it is */
    uint64_t device; /* of all that is on one card, or in /tmp */
} Details;
```

`list` of a whole folder leaves `id` 0, since finding it may take long. What `id` and `device` mean is in
[Which file it is](folder.md#which-file-it-is). What isn't a file or folder has 0 in both.

```c fragment
void names_tell(Names *names, const Details *details);
```

From `list` of one name in a folder: the details of that name, so that who asked reads its values from them, and not
with a `get` for each. [`folder_list_fields`](folder.md#folder_list_fields) calls it. Without it, each value is asked for.

## For the kernel

### resolver_init

```c fragment
void resolver_init(void);
```

`kernel_start` calls it once, before the modules start.

### resolver_open

```c fragment
Error resolver_open(const char *path, unsigned how, OpenResource **open);
```

From threads only, and it may wait for a card. It uses about 2 KB of the stack. After an error `*open` is
NULL.

`how` is `OPEN_READ`, or `OPEN_WRITE`, which can read too, with any of these:

- `OPEN_CREATE`: creates the file if it is missing.
- `OPEN_NEW`: creates it; `ERROR_FILE_EXISTS` if anything is there.
- `OPEN_EMPTY`: cuts it to size 0. Its marks stay. It does so at once, whoever has the file open, so
  `stream_open`, `block_open` and `db_open` don't pass it on: they empty the file themselves.
- `OPEN_END`: each write goes to the end. For the calls of programs, not for modules.

The errors:

- `ERROR_BAD_REQUEST`: one of these without `OPEN_WRITE`.
- `ERROR_FILE_NOT_FOUND`: nothing has that name.
- `ERROR_FILE_NOT_FOLDER`: there are names after something that isn't a folder.
- `ERROR_FILE_BAD_NAME`: it doesn't begin with `/`, or is too long, maybe because of a link; or
  the card doesn't accept a name.
- `ERROR_FILE_TOO_MANY_LINKS`: see [Links](#links).
- `ERROR_GONE`: the device went away meanwhile, or has nothing in it.
- Any other: what the module answered.

What comes is never a link.

### resolver_close

```c fragment
void resolver_close(OpenResource *open);
```

Once for each `resolver_open`, also after the device went away.

### resolver_begin, resolver_end

```c fragment
Error resolver_begin(OpenResource *open, Resource **resource);
void resolver_end(OpenResource *open);
```

Around each call to a function of the resource, so that its device doesn't go away in the middle.
`ERROR_GONE` if it already has; then there is no `resolver_end`.

```c fragment
OpenResource *open;
Resource *resource;
bool is_file = false;

if (resolver_open("/sd/a.txt", OPEN_READ, &open) == OK) {
    if (resolver_begin(open, &resource) == OK) {
        is_file = resource->type == RESOURCE_FILE;
        resolver_end(open);
    }
    resolver_close(open);
}
```
