/* What the kernel asks of the platform it runs on: threads, locks, time, memory.
 * Each folder of platform/ implements it. Full description: doc/internals/platform.md */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "platform_types.h" /* Lock and IrqLock, from the platform's folder */
#include "program-types.h"  /* FOREVER */

/* From the lowest. Those of programs are all below the kernel's own. */
enum {
    PRIORITY_PROGRAM_LOW = 1,
    PRIORITY_PROGRAM_NORMAL,
    PRIORITY_PROGRAM_HIGH,
    PRIORITY_LOW,
    PRIORITY_NORMAL,
    PRIORITY_HIGH,
};

typedef struct Thread Thread;

/* The stack is in bytes. NULL if there is no memory. The Thread is invalid once run returns. */
Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority);

/* Of a thread that hasn't ended. */
void thread_set_priority(Thread *t, int priority);

/* NULL in a thread that thread_create didn't make. */
Thread *thread_self(void);

/* The current thread's name, also of one that thread_create didn't make. "?" without one. Works in a crash. */
const char *thread_own_name(void);

/* True if woken, false if the time ran out. A wake that came before counts, once; it may be
 * left over from an earlier wait, so check again, in a loop, what you were waiting for. */
bool thread_sleep(uint32_t ms);

/* From threads and interrupts, but not while holding an irq_lock. */
void thread_wake(Thread *t);

/* Not recursive, not from interrupts. */
void lock_init(Lock *l);
void lock(Lock *l);
void unlock(Lock *l);

/* For data shared with interrupts: a few instructions on plain memory, and no other call of
 * this interface until irq_unlock. */
void irq_lock_init(IrqLock *l);
void irq_lock(IrqLock *l);
void irq_unlock(IrqLock *l);

/* ---- Programs ---- */

/* A program in memory, with its libraries. */
typedef struct Code Code;
typedef enum {
    CODE_OK,
    CODE_NOT_A_PROGRAM,
    CODE_OTHER_PLATFORM,
    CODE_NO_MEMORY,
    CODE_NO_LIBRARY, /* a function or variable that isn't there, or a library that isn't good. The log says which */
    /* These two only from process_start_file. */
    CODE_REFUSED, /* the computer is stopping */
    CODE_TOO_MANY_ARGS,
} CodeStatus;

/* The gate: a program's only way into the kernel. */
typedef long Gate(long number, long a, long b, long c, long d, long e, long f);

/* The kernel's side of it. context is that of CodeRun. */
typedef long GateHandler(void *context, long number, const long args[6]);

typedef enum { CODE_FINISHED, CODE_CRASHED, CODE_STOPPED } CodeEndReason;
typedef struct {
    CodeEndReason reason;
    int result;      /* CODE_FINISHED: what the program returned */
    char what[64];   /* CODE_CRASHED: "write to 0x8" */
    char where[128]; /* CODE_CRASHED: "crash, hello.c:5", or in a library "add, numbers.c:12 of numbers.1" */
} CodeEnd;

#define CODE_FILES_MOST 17 /* the program and 16 libraries */

/* A whole file, in memory. */
typedef struct {
    const char *name; /* of a library, as others name it: "core.1", or a whole path */
    const char *path; /* of a library: another name for it, or NULL */
    const void *content;
    size_t size;
} CodeFile;

/* The name of the library number `index` that this file needs, in their order. NULL: there are no more, or
 * the file is damaged, which code_check says. It is inside the file. */
const char *code_needs(const void *file, size_t size, size_t index);

/* Whether the file is one of these, for this platform. CODE_NOT_A_PROGRAM: it isn't, or it is damaged. */
typedef enum { CODE_PROGRAM, CODE_LIBRARY } CodeKind;
CodeStatus code_check(const void *file, size_t size, CodeKind kind);

/* files[0] is the program, and the others are all the libraries that it and they need. Each library comes
 * before those that need it. The files may be freed afterwards. */
CodeStatus code_load(const CodeFile *files, size_t count, Code **code);

/* Only when no thread is running it. */
void code_unload(Code *code);

/* Bytes of its code and variables, its libraries', and what else it takes while it is loaded, such as the stack for its
 * calls on the Nano. Without the stack of the thread that runs it. */
size_t code_memory(const Code *code);

typedef struct {
    GateHandler *handler;
    void *context;     /* for both functions */
    size_t start_size; /* bytes at the top of the program's stack; 0: none, and the address is NULL */
    /* Fills them in. They stay at this address, aligned to 16, which the program's first function
     * gets. Must be short: it may use only about 500 bytes of stack. */
    void (*write_start)(void *context, void *to);
    void (*run)(void *); /* in the program: what this thread runs, and then start_size isn't used, and
                          * the result is 0. NULL: the program's first function */
    void *data;          /* for run */
} CodeRun;

/* Runs the program in this thread. Returns when it is over for this thread; the others go on. One thread
 * made by thread_create at a time, the first of the program; the further ones are from
 * code_thread_create. */
void code_run(Code *code, const CodeRun *run, CodeEnd *end);

/* As thread_create, for a further thread of a program. stack is what the program gets, and its other
 * threads can use it too, from now until code_run returns. `run` must call code_run with this code, once.
 * memory: where the stack is, `stack` bytes that the program can write, from 4 KB, both multiples of 16. What they
 * had is lost, they stay the program's, and nothing uses them for the stack once code_run has returned. NULL: new
 * memory. The PC takes new memory always.
 * Returns NULL: no memory, or too many threads: 64 on the PC, and with memory protection as many as
 * code_add_memory has areas left, of which one on given memory takes none. */
Thread *code_thread_create(Code *code, const char *name, void (*run)(void *), void *arg, void *memory,
                           size_t stack, int priority);

/* Ends the code_run that t is in, or its next one, with CODE_STOPPED. A call to the kernel is
 * woken, and ends first. t must not have ended; it may be this thread. */
void code_stop(Thread *t);

/* Stops the program that t runs, or its next one, until code_resume. When this returns, none of
 * its instructions is running. A call to the kernel goes on, and then stops before returning to
 * the program. code_stop still ends it. t must not have ended, and isn't this thread. */
void code_pause(Thread *t);
void code_resume(Thread *t);

/* From a call of the program, in the thread that runs it: from now on code_interrupt makes this thread run
 * `function`, which is in the program. NULL: nothing any more, and what was asked is forgotten. It also says
 * that a function that was running is over: the program may have left it by longjmp. A new code_run begins
 * without one. ERROR_NOT_SUPPORTED: on the Nano without
 * memory protection. */
Error code_set_interrupt(void (*function)(void));

/* Asks t to run its function: now if the program's own instructions are running, else at the end of its call,
 * which is woken, or of its pause. While the function runs it isn't interrupted: it runs once more after it
 * returns, however many times it was asked. True: nothing runs yet, so it will run as soon as it can. False:
 * it is running, or there is none. t must not have ended; it may be this thread. */
bool code_interrupt(Thread *t);

/* In a call: will the function run as soon as this call ends? Then a call that waits should end. */
bool code_interrupt_waits(void);

/* Only inside code_run: are all these bytes in the variables or code (not for writing) of the program or of
 * one of its libraries, the stack
 * of one of its threads that are in code_run, or what code_add_memory gave it? True for size 0. */
bool code_owns_memory(const void *p, size_t size, bool write);

/* What CodeRun's context was, in the code_run that this thread is in. NULL: it is in none. */
void *code_context(void);

/* After code_run, in the same thread: is this address in the stack that its program had, if that goes
 * away with the thread? False for given memory that it used. */
bool code_stack_has(const void *p);

/* From now on the program may read this memory, and write it if so. start is from mem_alloc_area, and
 * size at most what was asked for there. The same start twice counts twice, and can be written if one of
 * them said so; with two sizes, the larger one counts for both. ERROR_NO_MEMORY: also, with memory protection, if no area is left or start isn't as
 * mem_alloc_area gives it. Not for a Code whose program has ended. */
Error code_add_memory(Code *code, void *start, size_t size, bool write);
void code_remove_memory(Code *code, void *start);

/* ---- Others ---- */

/* Since the start; never goes back. */
uint64_t time_now_us(void);

/* NULL when there isn't enough. Aligned to 16 bytes, contents undefined. */
void *mem_alloc(size_t size);
void mem_free(void *p);

/* As mem_alloc, for code_add_memory: size becomes the area's, which may be up to twice as much. */
void *mem_alloc_area(size_t *size);

void random_bytes(void *buf, size_t size);

/* Works after a crash too: takes no lock and allocates nothing. */
void console_write(const char *text, size_t size);

/* As console_write, but the thread sleeps while the port is busy: never from an interrupt or with
 * an IrqLock. One thread at a time, those in link_write included. */
void console_send(const char *text, size_t size);

/* The bytes that have arrived on the console, at most size. Never waits: 0 if none. One thread
 * at a time. Works after a crash too. */
size_t console_read(char *buf, size_t size);

/* The PC link's bytes: the console's port on the Nano, a socket in the emulator. Both calls work
 * after a crash too. */

/* What has arrived, at most size. Never waits: 0 if none. One thread at a time, and never while
 * another one is in console_read: on both platforms these two take from the same bytes. */
size_t link_read(void *buf, size_t size);

/* Whole, or not at all if nobody is there. The caller keeps the log out meanwhile. The thread may
 * sleep: never from an interrupt or with an IrqLock. One thread at a time, those in console_send
 * included. */
void link_write(const void *bytes, size_t size);

/* Copies bytes of the image of /rom. ERROR_GONE: there is none. ERROR_BAD_REQUEST: past its end.
 * ERROR_NO_ANSWER: reading failed. From threads only, many at once. */
Error platform_rom_read(size_t offset, void *to, size_t size);

/* empty: the next start is an empty one, in which only the PC link starts, for a test. Only the next: any other
 * restart, a reset or a power cut brings the normal start. */
_Noreturn void platform_restart(bool empty);

/* The end of kernel_power_off: all is saved and the programs have ended, but the drivers still run. Ends the emulator;
 * a board shows that the power can be turned off, and nothing runs any more. */
_Noreturn void platform_power_off(void);

/* Is this an empty start? */
bool platform_start_is_empty(void);

/* ---- The kernel's tests, which come from the PC (pc-link/loaded-test.h) ---- */

/* What only this build of the kernel has, as text: a test must have been built for the same. */
const char *platform_build(void);

/* What the PC sends goes there, and the test runs there if the platform can. NULL: not enough. NULL can be
 * freed. */
void *test_memory_alloc(size_t size);
void test_memory_free(void *memory);

/* It never returns: it ends with loaded_test_end. */
typedef void TestEntry(const char *argument);

/* Makes what the memory has ready to run. The memory is the test's from then on, for ever, also after an error.
 * NULL: *reason says why, and stays there. One thread at a time. */
TestEntry *test_load(void *memory, size_t size, const char **reason);

/* The end after a crash. */
_Noreturn void platform_halt(void);

/* ---- Looking inside the kernel. After threads_freeze these take no lock and allocate nothing ---- */

#define CPU_TIME_UNKNOWN UINT64_MAX
typedef struct {
    const Thread *thread; /* NULL: not made by thread_create. Only to compare */
    char name[16];
    int priority;    /* PRIORITY_..., or 0 if thread is NULL */
    uint64_t cpu_us; /* processor time since it started, or CPU_TIME_UNKNOWN */
    size_t stack, stack_used; /* bytes; the most it has ever used. 0, 0: unknown */
} ThreadInfo;

/* Fills at most size entries and returns how many threads there are. */
size_t threads_list(ThreadInfo *list, size_t size);

/* Only this one. False, and info stays as it was, if it has ended. */
bool thread_info(const Thread *t, ThreadInfo *info);

typedef struct {
    size_t total, free, largest; /* bytes; largest is the largest free piece */
} MemInfo;
void mem_info(MemInfo *info);
/* The same as MemInfo's free, but quick: mem_info goes through the whole heap on the Nano. */
size_t mem_free_size(void);

/* Can all these bytes be read (or written) without a fault and without side effects? True for
 * size 0. An answer for now: another thread may free the memory. */
bool mem_accessible(const void *p, size_t size, bool write);

typedef struct {
    uintptr_t position; /* in the file of the program or library */
    char library[32];   /* the last part of its name, cut; "": it is in the program */
} CodePosition;

/* Where the program that t runs is: the next instruction or, in a call to the kernel, the instruction that
 * made it. t must not have ended. False: it runs no program, or the place is unknown, or outside the code of
 * the program and its libraries. */
bool thread_position(const Thread *t, CodePosition *position);

/* After a crash, or when kshell ends the OS: stops every other thread for good, wherever it is; its
 * locks stay taken. */
void threads_freeze(void);

#endif
