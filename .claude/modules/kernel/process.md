# process

The module `process` (task 7.8): running programs, `/proc`, and what each has open. The design: `design.md` "The module `process`". What each function does: `doc/internals/process.md`, `calls.md`. Loading and running are the platform's ([Platform](platform.md)); why it is so: DECISIONS "Programs and the gate (6.2)".

## Code map

| File | What it has |
|---|---|
| `kernel/process.h`, `kernel/process/process.c` | The list: starts, stops and pauses programs, and tells how they ended |
| `kernel/calls.h` | The numbers of the calls; programs include it |
| `kernel/process/calls.c` | The table from number to function, the calls, and the check of addresses (`process_memory_ok`). What it checked stays until the call ends: `memory_hold` in `handles.c` |
| `kernel/process/start-path.c` | `process_start_from` and `process_replace_from`: read the file, and give it to `process_load` or `process_load_next` of `process.c` |
| `kernel/process/libraries.h`, `.c` | The libraries of a program: finds them in `/rom/lib` and `/sd/lib`, reads them in the order of loading, and says in the log what is wrong (8.5.3) |
| `kernel/process/calls-kernel.h` | The calls that a module makes for its own `Process`, with the kernel's memory (7.8.5.5). They are in the `calls-*.c`, each beside the call of the programs, which checks the program's memory and uses it |
| `kernel/process/calls-process.c` | The calls about programs: `process_start`, and copying its description; `get_inherited` |
| `kernel/process/handles.h`, `.c` | What a program has open: the table from number to thing, the calls in progress on each, closing, and the end; and stopping all the calls of a module, also those without a handle (`process_stop_calls`, 3.5.3.1) |
| `kernel/process/calls-streams.c` | The calls for streams |
| `kernel/process/calls-blocks.c` | The calls for blocks. The memory of a mapped one is given and taken in `handles.c` |
| `kernel/process/inherited.h`, `.c` | What a program inherits: held while it starts, given to it, and found by its label |
| `kernel/process/calls-databases.c` | The calls for databases and folders |
| `kernel/process/calls-files.c` | `file_copy` and `file_move`: each is a job around the call of `copy` |
| `kernel/process/jobs.h`, `.c` | The jobs: the list of each program, `/proc/12/jobs`, and cancelling them, also at the end of the program |
| `kernel/process/calls-resources.c`, `kernel/wait.h` | The calls for anything open: `res_wait`, `res_flush`, `res_info`, `res_lock`, `res_unlock`; and `Wait`, which programs include |
| `kernel/resource-info.h` | `ResourceInfo`, what `res_info` gives; programs include it |
| `kernel/process/locks.h`, `.c` | The locks: who has each and who waits; free again when the holder ends |
| `kernel/process/signals.h`, `.c` | `/proc/12/signals`: "stop", telling a parent how its child ended, and `process_tell`. What follows from a "stop" (the end, the 2 seconds, the thread), and interrupting the main thread (`process_interrupt`), is in `process.c` |
| `kernel/process/memory-more.h`, `.c` | The pieces of `memory_more`: their sizes, the list, and freeing them at the end. What `memory_limit` counts is `process_count_memory`, in `process.c` |
| `kernel/process/names.h`, `.c` | The names that programs registered: the list, and their links and folders in `/proc` |
| `kernel/process/folder.c` | `/proc`: the list of numbers, `12/info`, `12/settings`, `12/pause`, and removing a number. The pause itself is `process_change_pause`, in `process.c`. The rest of what a program's folder has goes here |
| `kernel/process/threads.c` | The threads of a program: starting them, what each does at its end, and looking at them. The last to leave calls `process_over` of `process.c` |
| `kernel/process/look.h`, `.c` | What a program and its threads are doing, for kshell, also after a crash: `process_details` and the three after it, and how the other files let it look at their lists |
| `kernel/process/threads-folder.c` | `/proc/12/threads` |
| `kernel/process/owned-folder.h`, `.c` | The `shared` of a program or thread: made by the first open, ended once. What is in it is `kernel/ipc.c`'s |
| `kernel/process/given.h`, `.c` | `res_give`, and taking what another program gave, when an open was `ERROR_WRONG_TYPE` |
| `kernel/process/program-memory.h`, `.c` | `copy_in`, `copy_out`, `copy_text_in`, `copy_path_in`: what comes from a program's memory and goes to it |
| `kernel/process-start.h` | `ProcessDescription` and `ProcessStart`; programs include it |
| `kernel/process/start-memory.h`, `.c` | Measures and writes a `ProcessStart` with its texts, in one piece |
| `kernel/process/process_internal.h` | Only for that folder and the tests: `Process`, how a call ends its program, and `process_self` |
| `platform/pc/start-program.c` | The emulator's `--program`: reads the file, starts it, logs its end |
| `test/programs/program.h` | The calls as functions, for the test programs, until the SDK |
| `test/programs/resources.h`, `resources.c` | The calls for resources as functions, linked into each test program |
| `test/programs/start.c` | Linked into each test program: from `program_entry` to `main` |
| `test/programs/start-memory.c`, `start-bytes.c` | Look at what they got when they started: the `ProcessStart`, or the plain bytes of `code_run` |
| `test/programs/hello.c` | The example of `make run PROGRAM=hello` |
| `platform/pc/code.c`, `code_owns_memory` | Whose memory it is. A call that gives a program more memory must tell it, or `make test-memory` refuses that memory |
| `test/kernel/processes.c` | The list and the calls, on both platforms |
| `test/kernel/process-module.c` | A module in `/proc`, its calls, and `process_forget_all` |
| `test/kernel/process-start.c` | Programs that start others, with `start-other.c`, `start-wait.c`, `start-five.c` and `start-wrong.c` of `test/programs/` |
| `test/kernel/process-libraries.c` | The libraries that a program needs, with `use-links.c` and `use-one.c` of `test/programs/`, and the libraries of `test/libraries/links.h`; `/rom/lib` only in the emulator |
| `test/kernel/process-folder.c` | `/proc`: names, `info`, removing, what is open while its program ends, many threads |
| `test/kernel/process-streams.c` | Handles, with threads of the kernel, and the calls for streams, with `use-streams.c` of `test/programs/` |
| `test/kernel/process-blocks.c` | The calls for blocks and what they map, with `use-blocks.c` of `test/programs/` |
| `test/kernel/process-waiting.c`, `process-locks.c` | `res_wait` and `res_flush`, with `use-waits.c`; the locks, with `use-locks.c` and with threads of the kernel; only in the emulator |
| `test/kernel/memory-more.c` | `memory_more`, with `use-memory.c`; only in the emulator |
| `test/kernel/process-look.c`, `test/kernel/look-tests.h` | `process_details` and the others, with `use-locks.c`, `use-waits.c`, `use-threads.c` and `use-memory.c`; only in the emulator |
| `test/pc/look-crash.c` | The same after a crash, with each lock taken and with damaged lists; run by `test/pc/crashes.sh` |
| `test/kernel/process-info.c` | `res_info` and `block_from_stream`, with `use-info.c`; only in the emulator |
| `test/kernel/program-tests.h` | Starts one test program many times, with a letter for what it does |
| `test/kernel/process-inherited.c` | What programs inherit, with `inherit.c` of `test/programs/` |
| `test/kernel/process-databases.c` | The calls for databases, with `use-databases.c` of `test/programs/`; only in the emulator, as the two below |
| `test/kernel/process-names.c`, `process-settings.c` | Registered names, with `register.c` of `test/programs/`, and `12/settings` |
| `test/kernel/process-signals.c` | `signals`, the end of a parent, and saving before the computer stops, with `signals.c` of `test/programs/`; only in the emulator, as those above |
| `test/kernel/process-on-signal.c` | `process_on_signal`: calculations, waits, copies and the end, with `on-signal.c` and `on-signal.h` of `test/programs/`; on both platforms |
| `test/kernel/process-pause.c` | `12/pause`, with `pause.c` of `test/programs/`; only in the emulator, as those above |
| `test/kernel/process-threads.c` | Threads, how they end, `12/threads`, with `use-threads.c` of `test/programs/` |
| `test/kernel/process-replace.c` | `process_replace`, with `replace.c` of `test/programs/` |
| `test/kernel/process-copy.c` | Copies by programs and by a module, and their jobs, with `use-files.c` of `test/programs/` |
| `test/kernel/process-shared.c` | `12/shared` and `12/threads/2/shared`, with `use-shared.c` of `test/programs/` |
| `test/kernel/process-given.c` | Giving to programs that already run, with `give.c` of `test/programs/`; on both platforms |
| `test/kernel/process-tests.h` | Help for the tests of `/proc` |
| `test/nano/priority.c` | Which of two stuck programs runs; `kshell-program.c` has one with `high` |
| `test/platform/stuck.c` | Stuck programs, also through the list |
| `test/pc/calls.sh` | `calls.h` and `doc/internals/calls.md` must agree |
| `test/kernel/introspection-programs.c` | Also `process_self`, inside a call |

## The calls of programs

All are built: `doc/internals/calls.md`, `process.md`. The pointer that `thread_start` gives is provisional (OPEN_QUESTIONS).

## Decisions

- **2027-01-01, A thread on a stack that the program gives, as built (7.36).** (Claude.) Why it exists is in `posix.md`, "`pthread_create` gives its thread the stack (8.3.3, 7.36)".
  - On the Nano an address in such a stack is checked as any other memory of the program. Why: it may be in a mapped block that another thread closes, and the kernel would then write to memory that isn't the program's.
  - `code_stack_has` is false for it, so the platform decides whether a thread waits at its end for the calls of others. Why: on the PC the thread has another stack, which does go away.
  - A fault with `sp` below it is a `stack overflow`; with `sp` above it, not. Nothing looks at each call.
  - The memory is filled first, so that `stack_used` is known: 0.085 ms for 64 KB.
- **2026-12-31, The libraries of a program, as built (8.5.3).** (Claude.) What was decided before is in `posix.md`, "Libraries are in `/rom/lib`, then `/sd/lib` (8.5)" and those after it.
  - `CodeFile` has a second name, `path`. Why: a library can be named `core.1` by one file and `/sd/lib/core.1` by another, and the loader, which compares names, must see one library.
  - The user tests start the emulator with an empty card. Why: `/sd/lib` needs one. On the Nano `user/programs` writes `user-test.1` to the user's card, and removes it.
- **2026-12-28, `process` absorbs `program.c` (7.8.1).** (Andre.) One list and one struct for each running program, in `kernel/process/`, in several small files. "Process" is a program that runs; "program" is only the file. Rejected: `process` on top of `program.c` (two lists that must agree at every start, end and pause).

- **2026-12-28, Arguments, `env` and `folder` are in the program's memory from the start (7.8.1).** (Andre.) The kernel writes them at the top of the program's stack and gives their address to its first function, as Linux does. Why: `main(argc, argv)` is ready without a call. The cost: a limit, 16 KB for all, out of the stack's 64. Rejected: calls that ask for them.

- **2026-12-28, Small choices of the arguments in memory (7.8.1.2).** (Claude.)
  - `process_start_file` still returns `CodeStatus`, so too many arguments are `CODE_TOO_MANY_ARGS`, beside `CODE_REFUSED`. `ERROR_PROCESS_TOO_MANY_ARGS` is in the list of errors, and `process_start_from` translates a `CodeStatus` to it (7.8.1.3).
  - `ARGUMENTS_SIZE` counts all: the struct, the two lists and the texts. Why: it is what comes out of the stack.
  - Without a folder it is `/`, as in `process_start`. `env` is never NULL for the program: without any, it is an empty list.
  - `program_entry` in `test/programs/start.c` is weak. Why: `start-bytes.c`, which tests `code_run` with plain bytes, needs its own.

- **2026-12-29, Small choices of `process_start` (7.8.1.3).** (Claude.)
  - A parent that is ending or has ended starts nothing, `ERROR_STOPPED`, also when the kernel asks for it. Why: one rule for a parent stopped at any moment of the load.
  - The address for the number is checked before anything starts. Why: a bad one would leave a program that nobody knows about.
  - `process_start_file` stays as it was, for what is in memory and for who needs the ended event; both end in `process_load`, internal.
  - A path may be as long as `ARGUMENTS_SIZE` when it comes from the program. Why: the resolver measures it only after cleaning it.
  - `ProcessInfo` has `parent` too.

- **2026-12-29, Small choices of `/proc` (7.8.1.4).** (Claude.)
  - Its folders have no `get`: the resolver takes the values of each name, such as `12/type`, from what `list` tells. Why: less code, and the details are in one place.
  - A folder also tells the types `database`, `stream` and `block` (`kernel/resolver/folder.c`). Why: it said "file" for a database, and `ipc` needs the other two.
  - `memory` counts code, variables, stack, and on the Nano the 16 KB for its calls, without the spare below each stack.
  - `process_folder_init` is apart from `processes_init`. Why: a test can have programs without the resolver.
  - A program's name is never cut in the middle of a character. Why: it is a text of a database.

- **2026-12-29, Small choices of the handles (7.8.2.1).** (Claude.)
  - One lock, and one list of the calls in progress, for all programs. Why: the resolver asks only whether this thread must stop waiting, and a thread of the kernel (`pc-link`) can also use a program's handles.
  - A program's first call in progress needs no memory; further ones at the same time do. Why: a program with one thread can still save and close when memory has run out.
  - At most 65,535 things open. Why: -1 is then never a handle.
  - A close returns at once, also with another thread in a call. That call closes the thing when it ends, and an error of saving goes to the log. Why: nobody is left to be told.
  - 16 KB is enough for the kernel's stack of a program. Measured: 3,304 bytes in the deepest call, saving a database of 31 levels as text in a file of a card; 3,008 for starting a program. (Was in OPEN_QUESTIONS since 5.1.3.1.)

- **2026-12-29, Small choices of what is inherited (7.8.2.2).** (Claude.)
  - All is held before the file is read, and let go after the start, also when it fails. Why: the parent may close it in another thread meanwhile.
  - The place in the table of handles remembers that what is in it was inherited. Why: a handle's number comes again after 65,535 uses, and a label that was closed must not lead to another thing.
  - A label that is too long is "bad request" when given, but "not found" when asked for: nobody can have given it. Labels don't count for `ARGUMENTS_SIZE`, since they stay in the kernel.
  - Resources with parent 0 are "bad request": the kernel has no handles.
  - One thing with two labels is two handles. Why: each is closed by itself, as `output` and `error` are.
  - `HandleType` is in `calls.h`. Why: one call for all types takes it, so its numbers are of the programs too.

- **2026-12-29, Small choices of names and settings (7.8.3.3).** (Claude.)
  - Names have a list and a lock of their own, with the program's number and not a pointer to it. Why: a link needs only the number, so one that is open doesn't keep the program in memory.
  - They go away right after the program's code, before what it had open is closed and before the ended event. Why: who hears of the end can already use the name.
  - In `/proc` they come after the numbers, in alphabetical order. Why: the list is read one name at a time without the lock, and "the next one after this" then never gives one twice.
  - A folder of names is only there while a name is inside it. One that is open meanwhile is `ERROR_GONE`, and works again if somebody registers a name there.
  - Registering a name tells nobody, as the start of a program (OPEN_QUESTIONS).

- **2026-12-29, Small choices of the calls for blocks (7.8.2.3).** (Claude.)
  - 8 things mapped at once with memory protection, one area each. Why: 5.1.4.2 left 8 of the processor's entries free, not the 12 of the plan.
  - After a `block_map` that finds no area, the block stays open, but its size is fixed until it closes. Why: the resolver has mapped it by then, and a mapping lasts until the close.
  - Without `OPEN_WRITE` the program's mapping is only for reading. Why: the kernel would never save what it wrote there.
  - The same memory given twice counts twice, and stays writable until the last removal. Why: a program can have a block open twice, once only to read.
  - All files and blocks in memory get such memory when they are mapped or created, also if no program maps them. Why: nobody knows it then, and moving them later would break the pointers.

- **2026-12-29, Small choices of the calls for databases (7.8.2.4).** (Claude.)
  - One call reads and one changes a value of any type, with the `DbType`. The type and the comment have calls of their own. Why: neither is a value, and "null" would otherwise have to mean "only the type".
  - Every value to set passes by address, a bool too. Why: one way for all.
  - A key has at most 4,095 bytes, and a text 1 MB with its zero; beyond that it is `ERROR_BAD_REQUEST`. NULL as a text is a bad address, and ends the program.
  - Closing takes the type. Why: `stream_close` of a database would have closed it.
  - `db_undo` and `db_keys_end` return nothing, as in the kernel, so there a wrong handle goes unnoticed. The calls below them do answer it.
  - In a test on the board, measure free memory without the values of the test's own module. Why: the same values may take a few bytes more another time, in blocks that were left larger.

- **2026-12-29, Small choices of waiting and locks (7.8.2.5).** (Claude.)
  - What a lock holds open is the resource (`OpenResource`), not what the handle is of (`Shared`), as the plan said. Why: a close then still saves, and ends a pipe, at once, though the thread has the lock.
  - That a holder died is kept in the `OpenResource`, until somebody takes the lock or the last user closes it. Why: one that comes for the lock later must hear it too, and nothing has to be cleaned up.
  - The locks use the turns of `waits.h`. Why: they already give the order of arrival, the limits and the stop.
  - `res_wait` with no streams sleeps by itself, without the resolver, and always ends with `ERROR_TIME_LIMIT`, as `stream_wait` does. Why: a test can have programs without the resolver.
  - `last_holder_died` can be NULL. Why: an empty block used as a mutex may guard nothing that can be half done.
- **2027-01-01, A free lock is taken without `waits.h` (7.37).** (Claude.)
  - Only if nobody is counted as waiting; else it goes through the turns, as before. Why: the order of arrival stays, and a free lock with its giving back takes 53 us on the Nano, not 78.
  - Four `HeldLock`s are static and used again. Why: `mem_alloc` with `mem_free` takes 4.5 us there, and free memory doesn't depend on whether a lock was ever taken.

- **2026-12-29, Small choices of `signals` (7.8.3.1).** (Claude.)
  - The time of the end by force is a field of the `Process`, which the thread `process` looks at. The plan had a list of numbers and times. Why: it can't reach another program with the same number, and needs no memory.
  - The stream's owner is the program's number, not its address. Why: who has the stream open can still write while the program goes away.
  - Opening its own `signals` with `OPEN_WRITE` doesn't count as opening it. Why: a program that only writes there doesn't read "stop".
  - When the computer stops during a pause of kshell, the programs that answer "stop" continue. Why: they couldn't save otherwise.
  - A "stop" from the kernel that ends the program takes no memory, and no room in the queue.
  - A parent that has ended by itself, and not only one that is ending, starts nothing more. Why: such a child would never hear of its parent's end.
  - A lost message is an error in the log. Why: the log has no level for warnings.

- **2026-12-29, Small choices of the pause of one program (7.8.3.2).** (Claude.)
  - A program that continues gets `continue`, if it opened its signals. The plan didn't have it, but DECISIONS "Pausing a program" (Andre) does.
  - A lock is held from the change until the parent is told, and when a program ends. Why: the messages come in the order of what happened, "ended" last.
  - A program that pauses itself waits in its call until the thread `process` has set the pause. Why: none of its instructions runs after it.
  - When the computer stops, programs paused in `/proc` continue too, without a message. Why: as after kshell's pause, they couldn't save otherwise.
  - `settings` can't be created or removed either, as `info` and `signals`.
  - A `pause` that is open when the program continues is `ERROR_GONE`, and works again if it is paused again. Pausing a program that is ending is `ERROR_GONE`.

- **2026-12-29, Small choices of `res_info` and `block_from_stream` (7.8.2.6).** (Claude.)
  - The path is in `Shared`, copied by `handle_add`. Why: who inherits the thing then has the path without anybody passing it on.
  - After `ERROR_GONE` the path is still given, and the other fields are zeros. Why: it says which file is gone.
  - `path_size` is 0 for a handle that isn't open. Why: a path that doesn't fit is `ERROR_BAD_REQUEST` too, and this tells the two apart.
  - A listing of keys is `ERROR_WRONG_TYPE` here, as the plan says, but `ERROR_BAD_REQUEST` in the other calls for anything open (7.8.2.5).

- **2026-12-29, Small choices of threads (7.8.4.2).** (Claude.)
  - A crash counts more than a stop that came before it. Why: the first end stops the other threads, and a real crash of one of them would be lost.
  - What a call uses, in a mapped block or in another thread's stack, stays until the call ends; the block closes, or the thread goes away, only then. Why: the call checks an address once, at its start, and would go on in freed memory. Freeing only when no call of the program is in progress could wait for ever, since a thread may always be in a read.
  - Between the kernel's own functions and the program's part of a stack there is room that nobody uses (`PROGRAM_STACK_GAP`, `FIRST_RUN_SPACE`). Why: a call of another thread may still write where the program's variables were while the thread is ending, and it damaged the kernel's functions there.
  - A thread's name that is too long is `ERROR_BAD_REQUEST`, not cut. Why: fail early.
  - The end of a thread that only returns isn't in the log. Why: a program may start many.
- **2026-12-29, Small choices of `memory_more` (7.8.5.1).** (Claude.)
  - Two threads that ask at once may get the same size. Why: the memory is found and filled with zeros without a lock, since a large piece takes long.
  - When no area of the memory protection is left, it fails at once, without trying smaller pieces. Why: a smaller one needs an area too.
  - After an error the address and the size are 0. Why: as the handles of the other calls.
  - What counts for `memory_limit` is in `process.c`. Why: the stacks of further threads use the same.
- **2026-12-29, Small choices of a module in `/proc` (7.8.5.5).** (Claude.)
  - `process_end` answers an `Error`, no longer a `bool`. Why: a module is there, but can't be ended, which isn't the same as no program.
  - `processes_list` has the modules too, marked. Why: `ps` shows them, and whoever counts can skip them.
  - `process_forget_all` leaves the other children with `parent` 0. Why: the next PC would hear of programs that it didn't start.
  - A module's table of handles is never freed. Why: the counts go on, so an old number of the last PC never means something of the next one.
  - At the end of the computer a module gets no "stop". Why: it has nothing to finish, and nobody waits for it.
  - The calls with the kernel's memory answer what a program would get, and each is in the same file as the program's call, which uses it. Why: they can't become different. Those that the PC won't have aren't split.

- **2026-12-29, Small choices of `process_replace` (7.8.5.2).** (Claude.)
  - The next program is a `Process` of its own that never goes on the list, and the running one takes its parts. Why: it is loaded with the same code as a start.
  - Once it is loaded, an exit or a crash of the old program's threads no longer counts, only a stop from outside. Then the replacement is still finished, and the new program ends before its first instruction. Why: one way through, and the old program's databases are saved.
  - A stop that was for the old program may come after the main thread has left it. The next `code_run` then ends at once, though the process isn't ending, and is called again. Why: no new call of the platform.
  - `memory_limit` doesn't refuse a larger program. Why: it doesn't end one either when it is lowered.
  - The numbers of threads go on. Why: what is open of `/proc/12/threads/2` never becomes another thread.
  - A "stop" that waits is found with `memory_stream_has`, which takes nothing from the stream. Why: the other messages stay for the new program, in their order.
  - `name` and `path` need the lock of the list now, but in the program's own threads (`process_name`, `process_give_path`).

- **2026-12-30, A function that runs on signals (7.8.5.4).** (Andre; "as on Linux" was his idea.) It completes DECISIONS "`signals` can interrupt the program".
  - It works on the PC, and on the Nano with memory protection. With `PROTECTION=0` the call is "not supported". Why: that build enters and leaves programs by another path, which would need assembly of its own, and is rarely used. Rejected: both ways on the Nano (Claude's first pick); not building it.
  - The program gives it with a call of its own, `process_on_signal(function)`, after it has opened its `signals`; NULL takes it back. Why: `signals` opens as any stream, and the C library gives the function only when the program asks for a handler. Rejected: one call that opens `signals` and takes the function.
  - The function gets nothing: it reads `signals`. Why: "`signals` is one for the program, and the C library reads it".
  - While it runs the kernel doesn't interrupt again; what arrives meanwhile runs it once more, after it returns. Why: as on Linux, it never runs inside itself, so many messages can't fill the stack. Replaces the provisional "only after the program has read the message".
  - A program that leaves it by `longjmp` calls `process_on_signal` again, which also runs it if something waits to be read. Why: the kernel can't see the `longjmp`; on Linux `siglongjmp` makes a call for the same reason.
  - A call that waits returns `ERROR_INTERRUPTED`, and the kernel never starts it again: the C library can, as `SA_RESTART`. A write that was partly done is OK with its count. Files, saving, closing and `process_start` aren't interrupted, and a limit of 0 never gives the error. Why: as on Linux.
  - Every message interrupts, but only "stop" cancels a `file_copy` or `file_move`. Why: a copy is one long call, so Ctrl-C must end it; the end of a program in the background must not.
  - Only the main thread may give it; without `signals` open it is an error, since "stop" would end the program before the function ran. `process_replace` forgets it. During a pause it waits. Without room on the stack the program crashes with "stack overflow". (Claude's picks, Andre agreed.)
- **2026-12-30, `process_on_signal`, as built (7.8.5.4.3).** What it does is in `doc/internals/process.md` "Being interrupted".
  - A write that was interrupted with a part in is OK only if the program asked for the count; the call itself checks it. Why: without the count, OK would say that all went in.
  - In a long write, a limit that has passed counts before the interruption. Why: a limit of 0 must never give `ERROR_INTERRUPTED`.
  - With `PROTECTION=0`, NULL is "not supported" too. Why: it is the platform's answer, and a program learns at once that this kernel can't.
  - `job_end` gets how the copy ended and gives back what the call says. Why: after it, the job may be freed.

- **2026-12-28, Inherited resources are a label and something open (7.8.2).** (Andre.) The list in the description has only resources that the parent has open, and the name: `InheritedResource`, "label". The child gets each with `get_inherited_stream` and its two sisters, and shares it with the parent, position included. Changes DECISIONS "What is handed over has a name" and "A program is started by a call of its own", which also had paths that the kernel opened. Why: one way instead of two, three fields fewer in a struct that is hard to change later, and the parent knows which file failed. The cost: the parent opens and closes each file itself, and one that forgets to close its end of a pipe leaves the reader waiting. Rejected: a path with `as` and `how` in the list; the names "hand over", "handle" and "shared"; numbers, as in Unix.

- **2026-12-28, A thread gets a pointer, not a list of resources (7.8.4).** (Andre, still a bit uncertain: OPEN_QUESTIONS.) `thread_start(name, run, data, stack, &number)`. Replaces DECISIONS "Starting a thread takes resources, not a pointer". Why: a thread can already use all that its program has open, so a list would only say which one is its own; it's also what Unix does. The cost: sharing memory no longer takes a deliberate effort.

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
  - Not in what Andre saw, chosen while writing the plans: with memory protection each further thread's stack takes one of the 8 areas (7.8.2.3; it said 12). Why: threads pass each other addresses in their stacks, so all must be reachable. OPEN_QUESTIONS.
  - The same: `/proc` lists a program that is ending until it is gone, with the state `ending`.

- **2026-12-26, A program stays on the list until its ended event has returned (6.2.2).** So `processes_end` waits for the event too, and nothing of a program runs once the drivers stop. `process_end` already answers false by then.
- **2026-12-26, The first thing that ends a program is the one reported (6.2.2).** A program stopped just before it calls exit is stopped, and the other way around. A fault of the processor is always told as a crash.
- **2026-12-26, `processes_init` comes before the drivers start, and a stop before it still counts (6.2.2).** Ctrl-C can come while the kernel starts, and `--program` must then start nothing.
- **2026-12-26, A program that had crashed or called exit when the pause came still ends during it (4.2.2).** Its event comes too. None of its own instructions runs any more, and holding it back would need code of its own.
- **2026-12-30, What kshell sees of a program, as built (4.3.9.2).** What it says is in `doc/internals/process.md` "process_details" and the three after it; why it is so is in `kshell.md` "`ps 12` in detail (4.3.9)".
  - The functions are in `look.c`, and each list is read by the file that owns it. Why: the lists stay private.
  - `waits_since` says with a parameter whether the list is damaged. Why: `waits.c` is the resolver's, and doesn't know `LookResult`.
  - What a thread waits for is read again if the lock that it wants changed meanwhile. Why: it could show as waiting for a lock that it has just got.
  - `process_memory_free` takes the lock of the pieces. Why: kshell may be counting them.
