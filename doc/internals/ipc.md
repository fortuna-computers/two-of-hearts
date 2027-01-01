# ipc.h

What programs create to communicate: streams, blocks, databases and [ptys](pty.md), by name (`kernel/ipc.h`). They are
used as any other [stream](stream.md), [block](block.md) or [database](database.md). Where they are says how long they last:

| Folder | What is in it stays |
|---|---|
| `/shared` | until somebody removes it, or the computer restarts |
| `/proc/12/shared` | until program 12 ends |
| `/proc/12/threads/2/shared` | until that thread ends |

- [Creating](#creating)
- [Those of a program or thread](#those-of-a-program-or-thread)
- [What a folder tells](#what-a-folder-tells)
- [Moving and removing](#moving-and-removing)
- [Databases](#databases)
- [Giving something open](#giving-something-open)
- [Who ends when](#who-ends-when)
- [Errors](#errors)
- [Looking](#looking)
- [Functions](#functions)
- [Inside](#inside)

## Creating

`/shared` is a [folder](folder.md), and so a database. Something new is an object with a `type`, and exists
after the flush, which programs do with [res_flush](calls.md#call-37-res_flush):

```c fragment
Database *shared;

db_open("/shared", OPEN_WRITE, &shared, NULL, 0);
db_set_empty(shared, "requests", DB_OBJECT);
db_set_text(shared, "requests/type", "stream");
db_set_int(shared, "requests/message", 100);
db_flush(shared);
```

The values come right after the object, in any order. Only `type` is required, `to` in a link, and the size of a pty:

| `type` | Value | | If missing |
|---|---|---|---|
| `"stream"` | `readers` | `"one"`: each message goes to one reader. `"everyone"`: to all | `"one"` |
| | `pipe` | true: it ends with its last writer | false |
| | `keep` | true, with `"everyone"`: a new reader starts with what is still kept | false |
| | `message` | the largest message, in bytes; 0 is plain bytes | 0 |
| | `queue` | how many bytes it holds, up to 1 MB | 4096 |
| `"block"` | `size` | bytes, all zeros | 0 |
| `"database"` | | it starts empty | |
| `"folder"` | | | |
| `"pty"` | `columns`, `rows` | the size of the terminal, 1 to 1,000 | both required |
| `"link"` | `to` | where it leads | |

- What each option of a stream does is in [memory-stream.h](memory-stream.md#the-kinds).
- A pty is a folder with two streams and a database, made together: see [pty.h](pty.md).
- A block of size 0 can be a mutex: every resource has a lock, and this one has nothing else.
- Several things in one flush are all created, or none if one of them is wrong. If the memory ends in the middle,
  those before it stay.
- Names are as in [`/tmp`](folder.md#names): up to 255 characters, and `A` isn't `a`.
- Opening doesn't create: `OPEN_CREATE` of a missing name is `ERROR_NOT_SUPPORTED`, since it is for files, which
  belong in `/tmp`.
- Creating leaves [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh) free. There is no largest number of things.

## Those of a program or thread

What only matters while a program runs goes in [its own `shared`](process.md#shared), so that nothing is left behind,
even after a crash. The path has the number that it finds in
[`process_own()`](process.md#what-a-program-finds-when-it-starts).

**A server and its client.** The requests come to a stream that all know, and each answer goes to a stream of the
client that asked:

```
client 12                                       server
  creates /proc/12/shared/answers
  writes "/proc/12/shared/answers"  ->  /shared/requests
                                                reads it, and opens that path
  reads /proc/12/shared/answers     <-          writes the answer
```

If the client ends first, the server's write is `ERROR_GONE`. If the server has its `requests` in its own `shared`, the
clients also hear when it ends, instead of writing where nobody reads. With a
[registered name](process.md#registered-names) they find it without its number: `/proc/player/1/shared/commands`.

**A pipe.** For `a | b`, a shell creates a stream with `pipe = true` in its own `shared`, opens it twice, to read and to
write, [gives](process.md#what-a-program-inherits) one to each program, and closes both. Pipes go on after their
owner, so `a` and `b` finish their work even if the shell ends.

**A mutex** for the threads of a program is a block of size 0, as in `/proc/12/threads/1/shared/list`, with
[res_lock](process.md#locks).

## What a folder tells

Each name has its `type`, `date` and the values it was created with, those that were missing too. `date` is when
it was created, and the `size` of a block is that of now. Folders and links also have `read_only`, always false,
and [`id` and `device`](folder.md#which-file-it-is).

None can be changed, nor can `date` or the marks be given to something new: `ERROR_NOT_SUPPORTED`. Only the size
of a block changes, with `block_resize`.

## Moving and removing

- Moving works among the folders of one `CreatedFolder`, such as `/shared` and those inside it. To another, such as
  the `shared` of a program, it is `ERROR_NOT_SUPPORTED`: the thing would change owner.
- With `replace`, a thing takes the place of another of its type. A link can replace anything but a folder, and
  be replaced so. Another type is `ERROR_FILE_EXISTS`.
- Moving or renaming changes nothing for who has it open.
- Removing takes away only the name, which is free for another. Who has the thing open goes on, and the last one
  who closes it frees it.
- A folder that isn't empty can't be removed, except a pty, which goes with what is in it. Inside a pty nothing can be
  created, moved or removed.

## Databases

What can't be in a TOML file can't be here either: a null is `ERROR_NOT_SUPPORTED`, and more than 1 MB as text
`ERROR_FILE_TOO_BIG`, both from the flush. Comments are kept.

To know that, each flush writes the whole text and throws it away. On the Nano, a flush of one change takes
0.8 ms in a database of 2 KB, and 37 ms in one of 100 KB.

## Giving something open

A program can give a stream, block or database that it has open to another that already runs, with
[res_give](calls.md#call-49-res_give): it puts it in a `shared` folder under a new name, and the other opens that path.
Here a server hands a visitor to a worker, program 20:

```
server 12                                            worker 20
  res_give(HANDLE(visitor),
           "/proc/20/shared/visitor1")
  writes that path to the worker's stream      ->    reads it
  closes its own handle                              stream_open of that path:
                                                     the same connection
```

It is for what a path alone can't pass on: a position in a file, a connection, or something whose name is gone.

- **It is the same open thing**, as [what a program inherits](process.md#what-a-program-inherits): one position in a
  file, and unsaved changes of a database too. It closes with its last user, so the giver may close its own handle at
  once, or end.
- **The first who opens it takes it**, with `stream_open`, `block_open` or `db_open`, and the name goes away. A second
  program gets `ERROR_FILE_NOT_FOUND`. To give a thing to three programs, give it under three names.
- **Where**: any `shared`, of the system, a program or a thread, and the folders inside. In the receiver's own, the giver
  may end before it is taken. In the giver's, it must still be running.
- **Opened in the wrong way**, it stays for the right program:

| Opened | |
|---|---|
| as another type, such as a stream with `block_open` | `ERROR_WRONG_TYPE` |
| to write, when the giver could only read | `ERROR_FILE_READ_ONLY` |
| with `OPEN_EMPTY` or `OPEN_END` | `ERROR_NOT_SUPPORTED`, since the giver has opened it already. `block_open` and `db_open` refuse `OPEN_END` as always |
| with `OPEN_NEW` | `ERROR_FILE_EXISTS` |
| with `OPEN_CREATE` | as without it |
| the writing end of a pipe, without `OPEN_WRITE` | it is taken, and a read is `ERROR_BAD_REQUEST`, as for the giver |

- **In the folder** it has the type `"given"`, a `date`, and in `open_as` how to open it: `"stream"`, `"block"` or
  `"database"`. Who [subscribed](database.md#hearing-of-changes) to the folder hears when it comes and when it is taken. It
  can be renamed and moved as anything else, and only `res_give` creates one.
- **Only a program's open takes it.** The kernel's own, such as those of kshell, of a copy and of the PC tool, are
  `ERROR_WRONG_TYPE`, so looking around takes nothing from the program that it is for.

**Never taken**, it stays open, and a pipe doesn't end:

| | |
|---|---|
| The owner of the folder ends | it is closed, and the unsaved changes of a database are saved. An error goes to the log |
| Somebody removes its name, or replaces it | it is closed without saving, unless somebody else has it open |
| In `/shared` | only the second, or a restart |

## Who ends when

A `CreatedFolder` belongs to somebody: `/shared` to the system, for ever, and the others to a program or
thread. When that goes away, the module `process` calls
[`created_folder_end`](#created_folder_end), and all the names go. For who has something of it open:

| | Removed by hand | Its owner ends |
|---|---|---|
| Stream | goes on | `ERROR_GONE`, also for who is waiting; what wasn't read is lost |
| Pipe | goes on, until its last writer | the same |
| Block, database | goes on, until its last user | the same |
| Folder | is empty, and takes no changes | `ERROR_GONE`; who subscribed to it is told |
| [Pty](pty.md#who-ends-when) | goes on | its streams as a stream, its `settings` as a database |

A stream that was removed by hand before has no owner any more, so it goes on.

## Errors

Those of a [folder](folder.md#errors), and:

| Error | |
|---|---|
| `ERROR_BAD_REQUEST` | no `type`, a value that isn't of that type, or options that make no sense together |
| `ERROR_NOT_SUPPORTED` | an unknown `type`, `"file"` or `"given"`; changing what exists; moving to another owner |
| `ERROR_NO_MEMORY` | too little would be left |
| `ERROR_GONE` | the owner ended |

## Looking

The [part](parts.md) `ipc` has these values, for kshell's `show ipc`:

| Value | |
|---|---|
| `things` | how many have a name, folders and links too; a pty is four |
| `folders` | how many `CreatedFolder`s there are, `/shared` too |

## Functions

For a module whose own folders have what was created in them. `/shared` uses the first two, and
`process` all of them.

### created_folder_new

```c fragment
CreatedFolder *created_folder_new(void);
```

An empty one. NULL without memory.

### created_folder_open

```c fragment
Error created_folder_open(CreatedFolder *folder, const char *inside, unsigned how,
                          Resource **resource);
```

What the module's own [`open`](resolver.md#resolver_add) answers for what is inside. `inside` is the path in the
folder, and `""` the folder itself. A `CreatedFolder` belongs to one `Place`, since only there an `open` and a
`close` never run at the same time.

```c fragment
static Error open_program(void *instance, const char *inside, unsigned how, Resource **resource)
{
    lock(&programs_lock); /* so that it doesn't end in between */
    Error e = shared ? created_folder_open(shared, inside, how, resource)
                     : ERROR_FILE_NOT_FOUND;
    unlock(&programs_lock);
    return e;
}
```

### created_folder_end

```c fragment
void created_folder_end(CreatedFolder *folder);
```

Removes all: see [Who ends when](#who-ends-when). Once, and the module can't use the folder any more, so its
`open` must not find it from before this call.

It closes what [was given](#giving-something-open) and nobody took, so it must be called without locks.

### created_folder_give

```c fragment
typedef struct GivenThing GivenThing;
struct GivenThing {
    ResourceType opens_as;
    void (*end)(GivenThing *thing, bool save);
    GivenThing *next;
};

Error created_folder_give(Resource *folder, const char *name, GivenThing *thing);
```

Puts something that is open in a folder of this module. The caller keeps what it needs in a larger struct, with the
`GivenThing` as its first member, and fills in the first two fields:

- `opens_as`: `RESOURCE_STREAM`, `RESOURCE_BLOCK` or `RESOURCE_DATABASE`.
- `end`: nobody took it, so it closes and frees it. Without `save` nothing may be saved: it is then called inside the
  `update` of a folder, and a database that is that folder would wait for it forever.

After an error the thing is still the caller's. `ERROR_NOT_SUPPORTED`: another module's folder, or that of a pty.
`ERROR_FILE_NOT_FOUND`: the folder was removed. Also `ERROR_FILE_EXISTS`, `ERROR_FILE_BAD_NAME`, `ERROR_NO_MEMORY` and
`ERROR_GONE`.

### created_given_take

```c fragment
Error created_given_take(Resource *resource,
                         Error (*accept)(GivenThing *thing, void *arg),
                         void *arg);
```

Takes it, and its name goes away. `resource` is open, with [`resolver_open`](resolver.md#resolver_open), and of the
type `RESOURCE_GIVEN`. `accept` says whether it may be taken, with the lock of `ipc` held; after its error, which is
returned, the thing stays there. After `OK` it is the caller's. `ERROR_FILE_NOT_FOUND`: another was faster.

### ipc_init

```c fragment
void ipc_init(void);
```

Registers `/shared`, empty, and the part. [`MODULE`](resolver.md#module) has the kernel call it.

## Inside

- A `Thing` is one name, with [`Named`](folder.md#resolvernamedh) as its first member. The resource of a folder,
  link or database is in its `Thing`. A stream or block is a resource of its own, which the `Thing` only points
  to, so its `Thing` goes as soon as the name does. So are the three in a pty, which are freed together.
- What was given is a `Thing` of the type `RESOURCE_GIVEN` with a `GivenThing`, which `ipc` never looks into: for
  `process` (`kernel/process/given.c`) it is one more user of what the handle is of.
- Nothing that was given is closed with the lock held, since that may save a file and closes things of this module. What
  lost its name waits in a list until the lock is free.
- A `CreatedFolder` counts which of its `Thing`s are open. After its end, the last close frees it.
- One lock covers all of them. The locks of a stream or block, and that of who waits, are taken inside it.
