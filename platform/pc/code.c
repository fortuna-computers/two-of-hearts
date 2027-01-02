/* Programs: their memory, their libraries', and the signals that bring their threads back. platform/shared/load.c puts
 * them there. */
#include <dlfcn.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "given-memory.h"
#include "kernel.h"
#include "load.h"
#include "log.h"
#include "pc.h"
#include "platform.h"

/* Threads that are in code_run with one Code, at most. */
#define THREADS_MOST 64

/* The program's part of a thread's stack. end 0: a free place. */
typedef struct {
    atomic_uintptr_t start, end;
} UsedStack;

struct Code {
    void *memory;       /* all of it, from mmap, or NULL */
    size_t memory_size; /* in whole pages */
    int files[CODE_FILES_MOST]; /* that of each part, in memory, open until the end: addr2line and the PC tool
                                 * read them. -1: none */
    CodeEntry *entry;
    uintptr_t entries; /* the list of the libraries' first functions, which the program only reads */
    size_t entries_size;
    size_t counted; /* towards the limit of the memory */
    uintptr_t page; /* Linux's size of a page */
    Lock giving;    /* for the changes of given and stacks, never held while the program runs */
    GivenList given;
    atomic_int further; /* threads from code_thread_create that aren't over */
    UsedStack stacks[THREADS_MOST]; /* read without the lock, by checks.c for many an access */
    size_t part_count;
    CodePart parts[]; /* the program, then its libraries */
};

/* ---- Loading ---- */

/* Counts the segments' memory. False if it doesn't fit. */
static bool reserve(Code *code)
{
    size_t total = 0;

    for (const CodePart *part = code->parts; part < code->parts + code->part_count; part++)
        for (size_t i = 0; i < part->count; i++)
            if (part->segments[i].p_type == PT_LOAD)
                total += part->segments[i].p_memsz; /* load_layout has seen that they are few and small */
    if (!memory_reserve(total))
        return false;
    code->counted = total;
    return true;
}

/* A file that exists only in memory, with a copy of the program or library. -1: errno says why. */
static int memory_file(const char *name, const char *from, size_t size)
{
    char short_name[32];

    snprintf(short_name, sizeof short_name, "%s", name);
    int file = memfd_create(short_name, MFD_CLOEXEC);
    while (file >= 0 && size > 0) {
        ssize_t n = write(file, from, size);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            int error = errno;
            close(file);
            errno = error;
            return -1;
        }
        from += n;
        size -= (size_t)n;
    }
    return file;
}

/* Not /proc/self: gdb, which opens the same path, would hang. */
static void file_path(int file, char *path, size_t size)
{
    snprintf(path, size, "/proc/%d/fd/%d", (int)getpid(), file);
}

/* The checks of make test-memory (checks.c), which GCC makes a program call. Nothing else of the emulator
 * is for programs. */
static void *find_check(const char *name)
{
    return strncmp(name, "__asan_", 7) == 0 ? dlsym(RTLD_DEFAULT, name) : NULL;
}

/* The pages with these addresses of the file: from the first one's start to the last one's end. */
static void find_pages(const Code *code, const ElfSegment *s, uintptr_t *start, uintptr_t *end)
{
    *start = s->p_vaddr / code->page * code->page;
    *end = (s->p_vaddr + s->p_memsz + code->page - 1) / code->page * code->page;
}

/* False if two segments with different permissions share a page: Linux protects only whole ones. */
static bool can_protect(const Code *code, const CodePart *part)
{
    for (size_t i = 0; i < part->count; i++)
        for (size_t j = 0; j < i; j++) {
            const ElfSegment *s = &part->segments[i], *other = &part->segments[j];
            uintptr_t start, end, other_start, other_end;

            if (s->p_type != PT_LOAD || other->p_type != PT_LOAD || s->p_memsz == 0 ||
                other->p_memsz == 0 || s->p_flags == other->p_flags)
                continue;
            find_pages(code, s, &start, &end);
            find_pages(code, other, &other_start, &other_end);
            if (start < other_end && other_start < end)
                return false;
        }
    return true;
}

/* Are these addresses of the file in the pages of one segment of variables? Otherwise they could be the
 * emulator's own memory. */
static bool in_variables(const Code *code, const CodePart *part, uintptr_t start, uintptr_t end)
{
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        uintptr_t first, last;

        if (s->p_type != PT_LOAD || s->p_memsz == 0 || !(s->p_flags & PF_W))
            continue;
        find_pages(code, s, &first, &last);
        if (start >= first && end <= last)
            return true;
    }
    return false;
}

/* Gives each segment its permissions, once it is filled in. errno says why it can't. */
static bool protect(const Code *code, const CodePart *part)
{
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        uintptr_t start, end;
        int permissions = (s->p_flags & PF_R ? PROT_READ : 0) | (s->p_flags & PF_W ? PROT_WRITE : 0) |
                          (s->p_flags & PF_X ? PROT_EXEC : 0);

        if (s->p_type != PT_LOAD || s->p_memsz == 0)
            continue;
        find_pages(code, s, &start, &end);
        if (mprotect((void *)(part->base + start), end - start, permissions) != 0)
            return false;
    }
    /* The variables that only the loader fills in, in whole pages. */
    for (size_t i = 0; i < part->count; i++) {
        const ElfSegment *s = &part->segments[i];
        uintptr_t start = s->p_vaddr / code->page * code->page;
        uintptr_t end = (s->p_vaddr + s->p_memsz) / code->page * code->page;

        if (s->p_type != PT_GNU_RELRO || start >= end)
            continue;
        if (!in_variables(code, part, start, end)) {
            errno = EINVAL;
            return false;
        }
        if (mprotect((void *)(part->base + start), end - start, PROT_READ) != 0)
            return false;
    }
    return true;
}

static CodeStatus load(const CodeFile *files, Code *code)
{
    const size_t count = code->part_count;
    uintptr_t low, high;
    CodeLayout layout;
    CodeStatus status = load_layout(files, count, code->parts, code->page, &layout, &low, &high);

    if (status != CODE_OK)
        return status;
    for (size_t i = 0; i < count; i++)
        if (!can_protect(code, &code->parts[i])) {
            log_error("platform", "cannot load %s: its code and variables share a page of memory",
                      files[i].name);
            return i == 0 ? CODE_NOT_A_PROGRAM : CODE_NO_LIBRARY;
        }
    if (!reserve(code))
        return CODE_NO_MEMORY;

    code->memory_size = layout.size + layout.alignment - code->page; /* Linux aligns only to a page */
    void *memory = mmap(NULL, code->memory_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory != MAP_FAILED)
        code->memory = memory;
    bool complete = code->memory != NULL;
    for (size_t i = 0; i < count && complete; i++) {
        const char *name = i == 0 ? files[0].name : code->parts[i].library;

        code->files[i] = memory_file(name, files[i].content, files[i].size);
        complete = code->files[i] >= 0;
    }
    if (!complete) {
        log_error("platform", "cannot load %s: %s", files[0].name, strerror(errno));
        return CODE_NO_MEMORY;
    }
    uintptr_t start = ((uintptr_t)memory + layout.alignment - 1) / layout.alignment * layout.alignment;
    code->entries = start + layout.entries;
    code->entries_size = layout.entries_size;

    status = load_fill(files, count, code->parts, &layout, start, find_check, &code->entry);
    if (status != CODE_OK)
        return status;
    /* Out of the data's cache, for the processors where the instructions have another. */
    __builtin___clear_cache((char *)start, (char *)start + layout.size);
    for (size_t i = 0; i < count; i++)
        if (!protect(code, &code->parts[i])) {
            log_error("platform", "cannot load %s: %s", files[i].name, strerror(errno));
            return i == 0 ? CODE_NOT_A_PROGRAM : CODE_NO_LIBRARY;
        }
    return CODE_OK;
}

CodeStatus code_load(const CodeFile *files, size_t count, Code **out)
{
    size_t parts_size;

    check_no_irq_lock("code_load");
    CodeStatus status = load_check(files, count, &parts_size);
    if (status != CODE_OK)
        return status;

    Code *code = calloc(1, sizeof *code + parts_size);
    if (!code)
        return CODE_NO_MEMORY;
    code->part_count = count;
    load_parts(files, count, code->parts);
    lock_init(&code->giving);
    for (size_t i = 0; i < CODE_FILES_MOST; i++)
        code->files[i] = -1;
    code->page = (uintptr_t)sysconf(_SC_PAGESIZE);

    status = load(files, code);
    if (status != CODE_OK) {
        code_unload(code);
        return status;
    }
    *out = code;
    return CODE_OK;
}

void code_unload(Code *code)
{
    check_no_irq_lock("code_unload");
    if (atomic_load(&code->further) > 0)
        kernel_crash("code_unload: a thread of the program isn't over");
    if (code->memory)
        munmap(code->memory, code->memory_size);
    for (size_t i = 0; i < CODE_FILES_MOST; i++)
        if (code->files[i] >= 0)
            close(code->files[i]);
    memory_release(code->counted);
    given_free(&code->given);
    free(code);
}

size_t code_memory(const Code *code)
{
    return code->counted;
}

/* ---- The program's memory ---- */

static bool inside(uintptr_t p, size_t size, uintptr_t start, uintptr_t end)
{
    return p >= start && p <= end && size <= end - p;
}

/* The loader makes some variables read-only once it has filled them in, in whole pages. */
static bool touches_read_only(const Code *code, uintptr_t p, size_t size)
{
    uintptr_t page = code->page;

    for (const CodePart *part = code->parts; part < code->parts + code->part_count; part++) {
        for (size_t i = 0; i < part->count; i++) {
            const ElfSegment *s = &part->segments[i];
            uintptr_t start = (part->base + s->p_vaddr) / page * page;
            uintptr_t end = (part->base + s->p_vaddr + s->p_memsz) / page * page;

            if (s->p_type == PT_GNU_RELRO && p < end && p + size > start)
                return true;
        }
    }
    return false;
}

Error code_add_memory(Code *code, void *start, size_t size, bool write)
{
    GivenPiece *piece;

    lock(&code->giving);
    Error e = given_add(&code->given, start, size, write, INT_MAX, &piece);
    unlock(&code->giving);
    return e;
}

void code_remove_memory(Code *code, void *start)
{
    lock(&code->giving);
    given_remove(&code->given, start);
    unlock(&code->giving);
}

static UsedStack *add_stack(Code *code, uintptr_t start, uintptr_t end)
{
    UsedStack *place = code->stacks;

    lock(&code->giving);
    while (place < code->stacks + THREADS_MOST && atomic_load(&place->end))
        place++;
    if (place == code->stacks + THREADS_MOST)
        kernel_crash("code_run: more than %d threads in one program", THREADS_MOST);
    atomic_store(&place->start, start);
    atomic_store(&place->end, end); /* last: until then it owns nothing */
    unlock(&code->giving);
    return place;
}

static void remove_stack(Code *code, UsedStack *place)
{
    lock(&code->giving);
    atomic_store(&place->end, 0);
    unlock(&code->giving);
}

static bool in_a_stack(Code *code, uintptr_t p, size_t size)
{
    for (UsedStack *s = code->stacks; s < code->stacks + THREADS_MOST; s++) {
        uintptr_t end = atomic_load(&s->end);

        if (end && inside(p, size, atomic_load(&s->start), end))
            return true;
    }
    return false;
}

/* Also called by checks.c, under its rules. */
bool code_owns_memory(const void *pointer, size_t size, bool write)
{
    const Thread *t = thread_self();
    uintptr_t p = (uintptr_t)pointer;

    if (!t || !t->program.code)
        kernel_crash("code_owns_memory called outside code_run");
    if (size == 0 || inside(p, size, t->program.stack_start, t->program.stack_end))
        return true;

    Code *code = t->program.code;
    if (given_owns(&code->given, p, size, write) ||
        (!write && inside(p, size, code->entries, code->entries + code->entries_size)))
        return true;
    for (const CodePart *part = code->parts; part < code->parts + code->part_count; part++) {
        for (size_t i = 0; i < part->count; i++) {
            const ElfSegment *s = &part->segments[i];
            uintptr_t start = part->base + s->p_vaddr;

            if (s->p_type == PT_LOAD && (s->p_flags & (write ? PF_W : PF_R)) &&
                inside(p, size, start, start + s->p_memsz))
                return !write || !touches_read_only(code, p, size);
        }
    }
    return in_a_stack(code, p, size); /* last: the other threads' are seldom used */
}

void *code_context(void)
{
    const Thread *t = thread_self();

    return t && t->program.code ? t->program.context : NULL;
}

bool code_stack_has(const void *p)
{
    const ProgramState *program = &thread_self()->program;

    return (uintptr_t)p >= program->stack_start && (uintptr_t)p < program->stack_end;
}

/* ---- Where it crashed ---- */

#define ADDR2LINE_LIMIT_MS 2000

/* Runs addr2line and reads its answer. False if it isn't installed or takes too long. */
static bool ask_addr2line(int file, uintptr_t offset, char *answer, size_t size)
{
    char path[48], position[24];
    char *arguments[] = { "addr2line", "-s", "-f", "-e", path, position, NULL };
    posix_spawn_file_actions_t files;
    posix_spawnattr_t attributes;
    sigset_t none;
    size_t length = 0;
    pid_t child;
    int ends[2];
    bool complete = false;

    file_path(file, path, sizeof path);
    snprintf(position, sizeof position, "0x%lx", (unsigned long)offset);
    if (pipe2(ends, O_CLOEXEC) != 0)
        return false;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&files, ends[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawnattr_init(&attributes); /* without the signals that the emulator blocks */
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK);
    int error = posix_spawnp(&child, arguments[0], &files, &attributes, arguments, environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&files);
    close(ends[1]);

    uint64_t limit = time_now_us() + ADDR2LINE_LIMIT_MS * 1000;
    while (!error && length < size - 1) {
        uint64_t now = time_now_us();
        struct pollfd wait = { .fd = ends[0], .events = POLLIN };

        if (now >= limit)
            break;
        /* A stop may interrupt either call. */
        int ready = poll(&wait, 1, (int)((limit - now) / 1000) + 1);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0)
            break;
        ssize_t n = read(ends[0], answer + length, size - 1 - length);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            complete = n == 0;
            break;
        }
        length += (size_t)n;
    }
    answer[length] = '\0';
    close(ends[0]);
    if (!error) {
        kill(child, SIGKILL); /* does nothing if it has ended */
        while (waitpid(child, NULL, 0) < 0 && errno == EINTR)
            ;
    }
    return complete;
}

/* The program or the library whose code has this instruction, or NULL. */
static const CodePart *part_at(const Code *code, uintptr_t instruction)
{
    for (const CodePart *part = code->parts; part < code->parts + code->part_count; part++) {
        for (size_t i = 0; i < part->count; i++) {
            const ElfSegment *s = &part->segments[i];
            uintptr_t start = part->base + s->p_vaddr;

            if (s->p_type == PT_LOAD && (s->p_flags & PF_X) &&
                inside(instruction, 1, start, start + s->p_memsz))
                return part;
        }
    }
    return NULL;
}

static bool in_code(const Code *code, uintptr_t instruction)
{
    return part_at(code, instruction) != NULL;
}

static void describe_place(const Code *code, uintptr_t instruction, char *where, size_t size)
{
    char answer[256], function[64], line[64], rest[sizeof line + sizeof ", " + 64];
    const CodePart *part = part_at(code, instruction);

    if (!part) {
        snprintf(where, size, "code outside the program");
        return;
    }
    CodePosition place = load_position(part, instruction);
    const char *of = place.library[0] ? " of " : "";
    if (ask_addr2line(code->files[part - code->parts], place.position, answer, sizeof answer) &&
        sscanf(answer, "%63s %63s", function, line) == 2 && function[0] != '?') {
        /* The function is what gives way, if it is all too long. */
        int length = snprintf(rest, sizeof rest, ", %s%s%s", line, of, place.library);
        snprintf(where, size, "%.*s%s", (int)size - 1 - length, function, rest);
    } else {
        snprintf(where, size, "position 0x%lx%s%s", (unsigned long)place.position, of, place.library);
    }
}

/* Linux had to put the program's registers on its stack, for a signal, and there was no room. */
static bool no_room_for_signal(const ProgramState *p, const Fault *fault)
{
    const uintptr_t red_zone = 128; /* of x86-64, below the stack pointer */

    return fault->from_linux &&
           fault->stack < p->stack_start + (uintptr_t)sysconf(_SC_MINSIGSTKSZ) + red_zone;
}

static void describe_fault(const ProgramState *p, char *what, size_t size)
{
    const Fault *fault = &p->fault;
    static const char *const accesses[] = {
        [ACCESS_UNKNOWN] = "access to", [ACCESS_READ] = "read from", [ACCESS_WRITE] = "write to"
    };

    if (fault->refused) {
        snprintf(what, size, "%s 0x%lx: not the program's memory", accesses[fault->access],
                 (unsigned long)fault->address);
        return;
    }
    if (no_room_for_signal(p, fault)) {
        snprintf(what, size, "stack overflow");
        return;
    }
    switch (fault->signal) {
    case SIGFPE:
        snprintf(what, size, "arithmetic error");
        break;
    case SIGILL:
    case SIGTRAP:
        snprintf(what, size, "invalid instruction");
        break;
    default:
        snprintf(what, size, "%s 0x%lx", accesses[fault->access], (unsigned long)fault->address);
    }
}

/* ---- Where it is ---- */

/* For a function that isn't the program's, but that it had called: that call, or 0. No stop may interrupt
 * it. */
static uintptr_t find_call(const Code *code)
{
    void *callers[16];
    int count = backtrace(callers, 16);

    for (int i = 0; i < count; i++)
        if (in_code(code, (uintptr_t)callers[i] - 1))
            return (uintptr_t)callers[i] - 1;
    return 0;
}

static void set_place(ProgramState *p, uintptr_t instruction)
{
    atomic_store(&p->place, in_code(p->code, instruction) ? instruction : 0);
}

void code_note_place(ProgramState *p, const void *context)
{
    uintptr_t instruction = interrupted_instruction(context);

    set_place(p, in_code(p->code, instruction) ? instruction : find_call(p->code));
}

static bool find_position(const ProgramState *p, CodePosition *position)
{
    if (atomic_load(&p->in_program) && !atomic_load(&p->paused))
        return false;
    uintptr_t place = atomic_load(&p->place); /* before code, which is set first */
    const CodePart *part = place && p->code ? part_at(p->code, place) : NULL;
    if (!part)
        return false;
    *position = load_position(part, place);
    return true;
}

bool thread_position(const Thread *t, CodePosition *position)
{
    pthread_mutex_t *mutex = (pthread_mutex_t *)&t->mutex;
    bool locked = !threads_frozen();

    /* So that the program can't be over, and its code gone, in between. */
    if (locked)
        pthread_mutex_lock(mutex);
    bool found = find_position(&t->program, position);
    if (locked)
        pthread_mutex_unlock(mutex);
    return found;
}

/* ---- Running, stopping, pausing and interrupting ---- */

/* What sigsetjmp returns when the program didn't get to its end. */
enum { WAY_STOPPED = 1, WAY_CRASHED };

static _Noreturn void leave(ProgramState *p, int way)
{
    atomic_store(&p->place, 0);
    atomic_store(&p->in_program, false);
    before_siglongjmp();
    siglongjmp(p->way_out, way);
}

/* Waits, before the program's next instruction, until it may go on. */
static void park(ProgramState *p)
{
    sigset_t stop, blocked, before;
    int number;

    /* Blocked, so that a signal between the check and the wait isn't lost: sigwait takes it. Not
     * sigsuspend, which would run the handler inside itself: ThreadSanitizer then leaves all
     * signals blocked. The program's function must wait for the end of the pause too. */
    sigemptyset(&stop);
    sigaddset(&stop, STOP_SIGNAL);
    blocked = stop;
    sigaddset(&blocked, INTERRUPT_SIGNAL);
    pthread_sigmask(SIG_BLOCK, &blocked, &before);

    /* Checks again after paused is false: a code_pause that came in between may have seen it
     * still true, and returned. */
    do {
        atomic_store(&p->paused, true);
        while (atomic_load(&p->pausing) && !atomic_load(&p->stopping))
            sigwait(&stop, &number);
        atomic_store(&p->paused, false);
    } while (atomic_load(&p->pausing) && !atomic_load(&p->stopping));

    pthread_sigmask(SIG_SETMASK, &before, NULL);
}

/* Does what was asked of the program from outside. */
static void obey(ProgramState *p)
{
    if (!atomic_load(&p->stopping) && atomic_load(&p->pausing))
        park(p);
    if (atomic_load(&p->stopping))
        leave(p, WAY_STOPPED);
}

/* A stop or a pause comes either before the checks, which see it, or after in_program is true,
 * and then its signal does the same. */
static void enter_program(ProgramState *p)
{
    atomic_store(&p->in_program, true);
    obey(p);
}

/* Runs the program's function if it was asked for and isn't running. Called while in_program is true, by the
 * gate and by the signal's handler, which may interrupt the gate here: `interrupted` lets only one of the two in.
 * What is asked meanwhile sends no signal that counts, so it is looked at again after each turn. */
static void run_interrupt(ProgramState *p)
{
    while (atomic_load(&p->asked) && !atomic_exchange(&p->interrupted, true)) {
        if (atomic_exchange(&p->asked, false))
            atomic_load(&p->interrupt)(); /* may never return: the program may leave it by longjmp */
        atomic_store(&p->interrupted, false);
    }
}

static long gate(long number, long a, long b, long c, long d, long e, long f)
{
    ProgramState *p = &thread_self()->program;

    set_place(p, (uintptr_t)__builtin_return_address(0) - 1); /* inside the instruction that called */
    atomic_store(&p->in_program, false);
    const long args[6] = { a, b, c, d, e, f };
    long result = p->handler(p->context, number, args);
    enter_program(p);
    run_interrupt(p); /* a plain call: the program expects to lose the temporary registers in a call */
    return result;
}

/* The signal may be late: then the program is over, or in the kernel, whose gate checks. */
static void on_stop(int number, siginfo_t *info, void *context)
{
    Thread *t = thread_self();
    int error = errno; /* of what the signal interrupted; the wait of a pause changes it */

    (void)number;
    (void)info;
    if (t && atomic_load(&t->program.in_program)) {
        code_note_place(&t->program, context);
        obey(&t->program);
    }
    errno = error;
}

/* On the program's own stack, so that its function can leave by longjmp. Linux keeps the registers. */
static void on_interrupt(int number, siginfo_t *info, void *context)
{
    Thread *t = thread_self();
    int error = errno;

    (void)number;
    (void)info;
    if (t && atomic_load(&t->program.in_program)) {
        ProgramState *p = &t->program;

        /* The function mustn't begin in a pause whose signal comes after this one. */
        if (atomic_load(&p->pausing) || atomic_load(&p->stopping)) {
            sigset_t stop, before;

            sigemptyset(&stop);
            sigaddset(&stop, STOP_SIGNAL);
            pthread_sigmask(SIG_BLOCK, &stop, &before); /* no stop may interrupt code_note_place */
            code_note_place(p, context);
            obey(p);
            pthread_sigmask(SIG_SETMASK, &before, NULL);
        }
        run_interrupt(p);
    }
    errno = error;
}

void code_init(void)
{
    /* ONSTACK: the program may have used all of its stack. */
    struct sigaction action = { .sa_sigaction = on_stop,
                                .sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK };

    /* NODEFER: after a longjmp out of the program's function nothing would unblock the signal. */
    struct sigaction interrupt = { .sa_sigaction = on_interrupt,
                                   .sa_flags = SA_SIGINFO | SA_RESTART | SA_NODEFER };

    sigaddset(&action.sa_mask, INTERRUPT_SIGNAL); /* its function would run on this handler's stack */
    sigaction(STOP_SIGNAL, &action, NULL);
    sigaction(INTERRUPT_SIGNAL, &interrupt, NULL);
}

void code_fault(const Fault *fault)
{
    Thread *t = thread_self();

    if (!t || !atomic_load(&t->program.in_program))
        return;

    ProgramState *p = &t->program;
    atomic_store(&p->in_program, false); /* no stop may interrupt backtrace */
    if (!p->fault.refused) {
        p->fault = *fault;
        if (fault->address < p->stack_start && p->stack_start - fault->address <= p->code->page &&
            !in_code(p->code, fault->instruction)) {
            /* The stack ran out in a function of ours that the program had called. */
            uintptr_t call = find_call(p->code);
            if (call)
                p->fault.instruction = call;
        }
    }
    leave(p, WAY_CRASHED);
}

/* The program's part of this thread's stack: all below end. */
static void find_stack(ProgramState *p, uintptr_t end)
{
    pthread_attr_t attributes;
    void *start;
    size_t size;

    int error = pthread_getattr_np(pthread_self(), &attributes);
    if (error)
        kernel_crash("cannot find a program's stack: %s", strerror(error));
    pthread_attr_getstack(&attributes, &start, &size);
    pthread_attr_destroy(&attributes);
    p->stack_start = (uintptr_t)start;
    p->stack_end = end;
}

/* Leaves room between the kernel's functions and the program's: after the program is over the kernel goes on
 * in this stack, and a call of another thread may still write to a variable that the program had there. */
__attribute__((noinline))
static int call_below(Code *code, const CodeRun *run, void *start)
{
    char room[PROGRAM_STACK_GAP];

    __asm__ volatile("" : : "r"(room) : "memory"); /* or the compiler would leave it out */
    ProgramState *p = &thread_self()->program;
    set_place(p, run->run ? (uintptr_t)run->run : (uintptr_t)code->entry);
    enter_program(p);
    int result = 0;
    if (run->run)
        run->run(run->data);
    else
        result = code->entry(gate, start);
    __asm__ volatile("" : : "r"(room) : "memory"); /* nor may it end before the program */
    return result;
}

static void run_program(Thread *t, Code *code, const CodeRun *run, CodeEnd *end)
{
    ProgramState *p = &t->program;

    pthread_mutex_lock(&t->mutex);
    bool stopped = atomic_exchange(&p->stopping, false);
    p->running = !stopped;
    pthread_mutex_unlock(&t->mutex);
    if (stopped) {
        end->reason = CODE_STOPPED;
        return;
    }

    p->code = code;
    p->handler = run->handler;
    p->context = run->context;
    p->fault = (Fault){ 0 };
    const size_t start_size = run->run ? 0 : run->start_size;
    char *const start = start_size > 0 ? __builtin_alloca_with_align(start_size, 16 * 8) : NULL;
    if (start)
        run->write_start(run->context, start);
    find_stack(p, start ? (uintptr_t)start + start_size
                        : (uintptr_t)__builtin_frame_address(0));
    UsedStack *stack = add_stack(code, p->stack_start, p->stack_end);

    /* The way out must be set before in_program is true, or a stop would jump nowhere. */
    switch (sigsetjmp(p->way_out, 1)) {
    case 0:
        end->result = call_below(code, run, start);
        atomic_store(&p->in_program, false);
        end->reason = CODE_FINISHED;
        break;
    case WAY_STOPPED:
        end->reason = CODE_STOPPED;
        break;
    default:
        end->reason = CODE_CRASHED;
        describe_fault(p, end->what, sizeof end->what);
        describe_place(code, p->fault.instruction, end->where, sizeof end->where);
    }
    remove_stack(code, stack);
    atomic_store(&p->place, 0);

    pthread_mutex_lock(&t->mutex);
    p->code = NULL; /* with the mutex, for thread_position */
    p->running = false;
    /* The next code_run begins without a function, and until then there is none to ask for. */
    atomic_store(&p->interrupt, NULL);
    atomic_store(&p->asked, false);
    atomic_store(&p->interrupted, false);
    /* The stop came as the program was returning. A crash is still told. */
    if (atomic_exchange(&p->stopping, false) && end->reason == CODE_FINISHED)
        *end = (CodeEnd){ .reason = CODE_STOPPED };
    pthread_mutex_unlock(&t->mutex);
}

void code_run(Code *code, const CodeRun *run, CodeEnd *end)
{
    Thread *t = thread_self();

    check_no_irq_lock("code_run");
    if (!t)
        kernel_crash("code_run called outside the kernel's threads");
    if (t->program.code)
        kernel_crash("code_run called by the program's own call to the kernel");
    *end = (CodeEnd){ 0 };
    if (run->run && !in_code(code, (uintptr_t)run->run)) {
        end->reason = CODE_CRASHED;
        snprintf(end->what, sizeof end->what, "bad function 0x%lx", (unsigned long)run->run);
        describe_place(code, (uintptr_t)run->run, end->where, sizeof end->where);
    } else {
        run_program(t, code, run, end);
    }
    if (t->further_of) {
        if (t->further_of != code)
            kernel_crash("code_run: thread %s was made for another program", t->name);
        t->further_of = NULL;
        atomic_fetch_sub(&code->further, 1);
    }
}

Thread *code_thread_create(Code *code, const char *name, void (*run)(void *), void *arg, void *memory,
                           size_t stack, int priority)
{
    (void)memory; /* the kernel's functions use the same stack, and need more than a program gives */
    /* One place is for the first thread. */
    if (atomic_fetch_add(&code->further, 1) < THREADS_MOST - 1) {
        Thread *t = thread_create_for(code, name, run, arg, stack, priority);
        if (t)
            return t;
    }
    atomic_fetch_sub(&code->further, 1);
    return NULL;
}

void code_stop(Thread *t)
{
    check_no_irq_lock("code_stop");
    /* All with the mutex held, so that t can't leave code_run and end in between. */
    pthread_mutex_lock(&t->mutex);
    atomic_store(&t->program.stopping, true);
    t->woken = true;
    pthread_cond_signal(&t->wake);
    if (t->program.running)
        pthread_kill(t->id, STOP_SIGNAL);
    pthread_mutex_unlock(&t->mutex);
}

static void set_pausing(Thread *t, bool pausing)
{
    pthread_mutex_lock(&t->mutex); /* as in code_stop */
    atomic_store(&t->program.pausing, pausing);
    if (t->program.running)
        pthread_kill(t->id, STOP_SIGNAL);
    pthread_mutex_unlock(&t->mutex);
}

void code_pause(Thread *t)
{
    /* Not thread_sleep, which would use up a wake that the caller waits for. */
    const struct timespec pause = { .tv_nsec = 1000000 };

    check_no_irq_lock("code_pause");
    set_pausing(t, true);
    while (atomic_load(&t->program.in_program) && !atomic_load(&t->program.paused))
        nanosleep(&pause, NULL);
}

void code_resume(Thread *t)
{
    check_no_irq_lock("code_resume");
    set_pausing(t, false);
}

Error code_set_interrupt(void (*function)(void))
{
    Thread *t = thread_self();

    check_no_irq_lock("code_set_interrupt");
    if (!t || !t->program.code)
        kernel_crash("code_set_interrupt called outside code_run");
    pthread_mutex_lock(&t->mutex); /* as in code_interrupt */
    atomic_store(&t->program.interrupt, function);
    if (!function)
        atomic_store(&t->program.asked, false);
    atomic_store(&t->program.interrupted, false);
    pthread_mutex_unlock(&t->mutex);
    return OK;
}

bool code_interrupt(Thread *t)
{
    ProgramState *p = &t->program;
    bool will_run = false;

    check_no_irq_lock("code_interrupt");
    pthread_mutex_lock(&t->mutex); /* as in code_stop */
    if (atomic_load(&p->interrupt)) {
        /* In this order: run_interrupt clears `interrupted` and then looks at `asked`. */
        bool asked_before = atomic_exchange(&p->asked, true);

        will_run = !atomic_load(&p->interrupted);
        if (will_run) {
            t->woken = true;
            pthread_cond_signal(&t->wake);
        }
        /* One signal is enough, and Linux keeps only so many of them. */
        if (will_run && !asked_before)
            pthread_kill(t->id, INTERRUPT_SIGNAL);
    }
    pthread_mutex_unlock(&t->mutex);
    return will_run;
}

bool code_interrupt_waits(void)
{
    const Thread *t = thread_self();

    return t && atomic_load(&t->program.asked) && !atomic_load(&t->program.interrupted);
}
