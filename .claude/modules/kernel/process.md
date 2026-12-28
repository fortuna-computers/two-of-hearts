# process

The module `process` (task 7.8): running programs, `/proc`, and what each has open. The design: `design.md` "The module `process`". What is built until 7.8a1: [programs](programs.md), which that task absorbs into this file, Code map included.

## The calls of programs

To move to `doc/` as each is built.

```c
typedef struct {
    const char *label;       /* "output" */
    Handle *open;            /* HANDLE(x): a Stream, Block or Database that the parent has open */
} InheritedResource;

typedef struct {
    const char *path;        /* the program's file */
    const char **args;       /* ends with NULL; the first is the program's name, as in C */
    const char **env;        /* "NAME=value"; ends with NULL. NULL: none */
    const char *folder;
    const InheritedResource *resources;
    int resource_count;
    bool ends_with_parent;
} ProcessDescription;

Error process_start(const ProcessDescription *description, int *number);
Error process_replace(const ProcessDescription *description);   /* returns only with an error */
Error process_register(const char *name);

Error get_inherited_stream(const char *label, Stream **stream);
Error get_inherited_block(const char *label, Block **block);
Error get_inherited_database(const char *label, Database **db);

/* Provisional (OPEN_QUESTIONS). stack: bytes, 0 for 64 KB */
Error thread_start(const char *name, void (*run)(void *), void *data, size_t stack, int *number);
int thread_number(void);

Error memory_more(void **address, size_t *size);
```

What a program finds in its memory when it starts:

```c
typedef struct {
    int number;              /* its own */
    int arg_count;
    char **args, **env;      /* each ends with NULL */
    const char *folder;
} ProcessStart;

int program_entry(Gate *gate, const ProcessStart *start);
```

## Decisions

- **2026-12-28, `process` absorbs `program.c` (7.8a).** (Andre.) One list and one struct for each running program, in `kernel/process/`, in several small files. "Process" is a program that runs; "program" is only the file. Rejected: `process` on top of `program.c` (two lists that must agree at every start, end and pause).

- **2026-12-28, Arguments, `env` and `folder` are in the program's memory from the start (7.8a).** (Andre.) The kernel writes them at the top of the program's stack and gives their address to its first function, as Linux does. Why: `main(argc, argv)` is ready without a call. The cost: a limit, 16 KB for all, out of the stack's 64. Rejected: calls that ask for them.

- **2026-12-28, Inherited resources are a label and something open (7.8b).** (Andre.) The list in the description has only resources that the parent has open, and the name: `InheritedResource`, "label". The child gets each with `get_inherited_stream` and its two sisters, and shares it with the parent, position included. Changes DECISIONS "What is handed over has a name" and "A program is started by a call of its own", which also had paths that the kernel opened. Why: one way instead of two, three fields fewer in a struct that is hard to change later, and the parent knows which file failed. The cost: the parent opens and closes each file itself, and one that forgets to close its end of a pipe leaves the reader waiting. Rejected: a path with `as` and `how` in the list; the names "hand over", "handle" and "shared"; numbers, as in Unix.

- **2026-12-28, A thread gets a pointer, not a list of resources (7.8d).** (Andre, still a bit uncertain: OPEN_QUESTIONS.) `thread_start(name, run, data, stack, &number)`. Replaces DECISIONS "Starting a thread takes resources, not a pointer". Why: a thread can already use all that its program has open, so a list would only say which one is its own; it's also what Unix does. The cost: sharing memory no longer takes a deliberate effort.

- **2026-12-28, The plan of `process` (7.8).** (Claude's picks, Andre agreed.)
  - What a program holds is a number that the kernel checks, never an address of the kernel. A wrong or closed one is an error.
  - A program's own number is in `ProcessStart`; a thread asks with `thread_number`.
  - The gate carries six values. Only `stream_read_from` has seven, so it passes the address of a small struct, hidden by the library.
  - `process_start` doesn't ask for the "executable" mark. The shell can.
  - A program that finishes normally has its databases saved. After a crash or an end by force, what wasn't flushed is lost.
  - `signals` has 4 KB. When it is full the kernel doesn't wait: the new message is lost, and the log says so.
  - The priorities of programs, `high` included, are below those of the kernel's threads. Why: a stuck program can't freeze the drivers or kshell.
  - `memory_limit`: none by default. It counts code, variables, stacks and the pieces of `memory_more`, not blocks. Beyond it, `memory_more` and `thread_start` are "no memory".
  - The pause of kshell and `/proc/12/pause` are separate, so leaving kshell doesn't continue what the user had paused.
  - `res_wait` takes at most 64 streams.
  - Not in what Andre saw, chosen while writing the plans: with memory protection each further thread's stack takes one of the 12 areas. Why: threads pass each other addresses in their stacks, so all must be reachable. OPEN_QUESTIONS.
  - The same: `/proc` lists a program that is ending until it is gone, with the state `ending`.
