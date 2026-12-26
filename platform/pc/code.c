/* Programs: Linux's own loader puts them in memory, and signals bring their threads back. */
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <link.h>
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

#include "kernel.h"
#include "log.h"
#include "pc.h"
#include "platform.h"

struct Code {
    void *library;
    int file; /* open until the end: if its number were reused, two copies would share variables */
    int (*entry)(Gate *);
    size_t memory; /* counted towards the limit */
    uintptr_t page; /* Linux's size of a page */
    uintptr_t base; /* add it to the file's addresses */
    size_t count;
    ElfW(Phdr) segments[];
};

/* ---- Loading ---- */

/* The mark of our programs, an ELF note; test/programs/start.c puts it there. */
#define MARK_NAME "TwoOfHearts"
#define MARK_TYPE 1

/* The emulator's own header, which the linker names: programs must be for the same processor. */
extern const ElfW(Ehdr) __ehdr_start __attribute__((visibility("hidden")));

static bool has_mark(const char *file, const ElfW(Phdr) *segment)
{
    size_t align = segment->p_align == 8 ? 8 : 4;
    size_t left = segment->p_filesz;
    const char *p = file + segment->p_offset;
    ElfW(Nhdr) note;

    while (left >= sizeof note) {
        memcpy(&note, p, sizeof note);
        size_t name_end = sizeof note + (size_t)note.n_namesz;
        size_t content = (name_end + align - 1) / align * align;
        size_t next = (content + note.n_descsz + align - 1) / align * align;

        if (note.n_type == MARK_TYPE && note.n_namesz == sizeof MARK_NAME && name_end <= left &&
            memcmp(p + sizeof note, MARK_NAME, sizeof MARK_NAME) == 0)
            return true;
        if (next >= left)
            break;
        p += next;
        left -= next;
    }
    return false;
}

/* dlopen trusts the file, and a cut one would be a fault, so everything is checked before it. */
static CodeStatus check(const char *file, size_t size, ElfW(Ehdr) *header)
{
    size_t machine_end = offsetof(ElfW(Ehdr), e_machine) + sizeof header->e_machine;
    bool marked = false;

    if (size < machine_end || memcmp(file, ELFMAG, SELFMAG) != 0)
        return CODE_NOT_A_PROGRAM;
    memset(header, 0, sizeof *header);
    memcpy(header, file, size < sizeof *header ? size : sizeof *header);
    if (header->e_machine != __ehdr_start.e_machine) /* at the same place in 32 and 64 bits */
        return CODE_OTHER_PLATFORM;
    if (size < sizeof *header || header->e_ident[EI_CLASS] != __ehdr_start.e_ident[EI_CLASS] ||
        header->e_type != ET_DYN || header->e_phentsize != sizeof(ElfW(Phdr)) ||
        header->e_phnum == 0 || header->e_phoff > size ||
        header->e_phnum > (size - header->e_phoff) / sizeof(ElfW(Phdr)))
        return CODE_NOT_A_PROGRAM;

    for (size_t i = 0; i < header->e_phnum; i++) {
        ElfW(Phdr) segment;

        memcpy(&segment, file + header->e_phoff + i * sizeof segment, sizeof segment);
        if (segment.p_offset > size || segment.p_filesz > size - segment.p_offset)
            return CODE_NOT_A_PROGRAM;
        if (segment.p_type == PT_NOTE && has_mark(file, &segment))
            marked = true;
    }
    return marked ? CODE_OK : CODE_NOT_A_PROGRAM;
}

/* Counts the segments' memory. False if it doesn't fit. */
static bool reserve(Code *code)
{
    size_t total = 0;

    for (size_t i = 0; i < code->count; i++)
        if (code->segments[i].p_type == PT_LOAD &&
            __builtin_add_overflow(total, code->segments[i].p_memsz, &total))
            return false;
    if (!memory_reserve(total))
        return false;
    code->memory = total;
    return true;
}

/* A file that exists only in memory, with a copy of the program. -1: errno says why. */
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

static CodeStatus open_library(const char *name, Code *code)
{
    char path[48];
    struct link_map *map;

    file_path(code->file, path, sizeof path);
    code->library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!code->library) {
        log_error("platform", "cannot load %s: %s", name, dlerror());
        return CODE_NOT_A_PROGRAM;
    }
    code->entry = (int (*)(Gate *))dlsym(code->library, "program_entry");
    if (!code->entry || dlinfo(code->library, RTLD_DI_LINKMAP, &map) != 0) {
        log_error("platform", "cannot load %s: %s", name, dlerror());
        return CODE_NOT_A_PROGRAM;
    }
    code->base = map->l_addr;
    return CODE_OK;
}

CodeStatus code_load(const char *name, const void *file, size_t size, Code **out)
{
    ElfW(Ehdr) header;

    check_no_irq_lock("code_load");
    CodeStatus status = check(file, size, &header);
    if (status != CODE_OK)
        return status;

    size_t segments_size = header.e_phnum * sizeof(ElfW(Phdr));
    Code *code = calloc(1, sizeof *code + segments_size);
    if (!code)
        return CODE_NO_MEMORY;
    code->file = -1;
    code->page = (uintptr_t)sysconf(_SC_PAGESIZE);
    code->count = header.e_phnum;
    memcpy(code->segments, (const char *)file + header.e_phoff, segments_size);

    if (!reserve(code)) {
        status = CODE_NO_MEMORY;
    } else if ((code->file = memory_file(name, file, size)) < 0) {
        log_error("platform", "cannot load %s: %s", name, strerror(errno));
        status = CODE_NO_MEMORY;
    } else {
        status = open_library(name, code);
    }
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
    if (code->library)
        dlclose(code->library);
    if (code->file >= 0)
        close(code->file);
    memory_release(code->memory);
    free(code);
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

    for (size_t i = 0; i < code->count; i++) {
        const ElfW(Phdr) *s = &code->segments[i];
        uintptr_t start = (code->base + s->p_vaddr) / page * page;
        uintptr_t end = (code->base + s->p_vaddr + s->p_memsz) / page * page;

        if (s->p_type == PT_GNU_RELRO && p < end && p + size > start)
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

    const Code *code = t->program.code;
    for (size_t i = 0; i < code->count; i++) {
        const ElfW(Phdr) *s = &code->segments[i];
        uintptr_t start = code->base + s->p_vaddr;

        if (s->p_type == PT_LOAD && (s->p_flags & (write ? PF_W : PF_R)) &&
            inside(p, size, start, start + s->p_memsz))
            return !write || !touches_read_only(code, p, size);
    }
    return false;
}

/* ---- Where it crashed ---- */

#define ADDR2LINE_LIMIT_MS 2000

/* Runs addr2line and reads its answer. False if it isn't installed or takes too long. */
static bool ask_addr2line(const Code *code, uintptr_t offset, char *answer, size_t size)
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

    file_path(code->file, path, sizeof path);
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

static bool in_code(const Code *code, uintptr_t instruction)
{
    for (size_t i = 0; i < code->count; i++) {
        const ElfW(Phdr) *s = &code->segments[i];
        uintptr_t start = code->base + s->p_vaddr;

        if (s->p_type == PT_LOAD && (s->p_flags & PF_X) &&
            inside(instruction, 1, start, start + s->p_memsz))
            return true;
    }
    return false;
}

static void describe_place(const Code *code, uintptr_t instruction, char *where, size_t size)
{
    char answer[256], function[64], line[64];

    if (!in_code(code, instruction))
        snprintf(where, size, "code outside the program");
    else if (ask_addr2line(code, instruction - code->base, answer, sizeof answer) &&
             sscanf(answer, "%63s %63s", function, line) == 2 && function[0] != '?')
        snprintf(where, size, "%s, %s", function, line);
    else
        snprintf(where, size, "position 0x%lx", (unsigned long)(instruction - code->base));
}

static void describe_fault(const Fault *fault, char *what, size_t size)
{
    static const char *const accesses[] = {
        [ACCESS_UNKNOWN] = "access to", [ACCESS_READ] = "read from", [ACCESS_WRITE] = "write to"
    };

    if (fault->refused) {
        snprintf(what, size, "%s 0x%lx: not the program's memory", accesses[fault->access],
                 (unsigned long)fault->address);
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

/* ---- Running, stopping and pausing ---- */

/* What sigsetjmp returns when the program didn't get to its end. */
enum { WAY_STOPPED = 1, WAY_CRASHED };

static _Noreturn void leave(ProgramState *p, int way)
{
    atomic_store(&p->in_program, false);
    siglongjmp(p->way_out, way);
}

/* Waits, before the program's next instruction, until it may go on. */
static void park(ProgramState *p)
{
    sigset_t stop, before;
    int number;

    /* Blocked, so that a signal between the check and the wait isn't lost: sigwait takes it. Not
     * sigsuspend, which would run the handler inside itself: ThreadSanitizer then leaves all
     * signals blocked. */
    sigemptyset(&stop);
    sigaddset(&stop, STOP_SIGNAL);
    pthread_sigmask(SIG_BLOCK, &stop, &before);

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

static long gate(long number, long a, long b, long c, long d, long e, long f)
{
    ProgramState *p = &thread_self()->program;

    atomic_store(&p->in_program, false);
    const long args[6] = { a, b, c, d, e, f };
    long result = p->handler(p->context, number, args);
    enter_program(p);
    return result;
}

/* The signal may be late: then the program is over, or in the kernel, whose gate checks. */
static void on_stop(int number)
{
    Thread *t = thread_self();
    int error = errno; /* of what the signal interrupted; the wait of a pause changes it */

    (void)number;
    if (t && atomic_load(&t->program.in_program))
        obey(&t->program);
    errno = error;
}

void code_init(void)
{
    /* ONSTACK: the program may have used all of its stack. */
    struct sigaction action = { .sa_handler = on_stop, .sa_flags = SA_RESTART | SA_ONSTACK };

    sigaction(STOP_SIGNAL, &action, NULL);
}

/* The program's stack ran out in a function of ours that it had called: finds that call. */
static void find_call(const Code *code, Fault *fault)
{
    void *callers[16];
    int count = backtrace(callers, 16);

    for (int i = 0; i < count; i++)
        if (in_code(code, (uintptr_t)callers[i] - 1)) {
            fault->instruction = (uintptr_t)callers[i] - 1;
            return;
        }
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
            !in_code(p->code, fault->instruction))
            find_call(p->code, &p->fault);
    }
    leave(p, WAY_CRASHED);
}

/* The part of this thread's stack below its caller, code_run. */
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

void code_run(Code *code, GateHandler *handler, void *context, CodeEnd *end)
{
    Thread *t = thread_self();

    check_no_irq_lock("code_run");
    if (!t)
        kernel_crash("code_run called outside the kernel's threads");

    ProgramState *p = &t->program;
    if (p->code)
        kernel_crash("code_run called by the program's own call to the kernel");
    *end = (CodeEnd){ 0 };

    pthread_mutex_lock(&t->mutex);
    bool stopped = atomic_exchange(&p->stopping, false);
    p->running = !stopped;
    pthread_mutex_unlock(&t->mutex);
    if (stopped) {
        end->reason = CODE_STOPPED;
        return;
    }

    p->code = code;
    p->handler = handler;
    p->context = context;
    p->fault = (Fault){ 0 };
    find_stack(p, (uintptr_t)__builtin_frame_address(0));

    /* The way out must be set before in_program is true, or a stop would jump nowhere. */
    switch (sigsetjmp(p->way_out, 1)) {
    case 0:
        enter_program(p);
        end->result = code->entry(gate);
        atomic_store(&p->in_program, false);
        end->reason = CODE_FINISHED;
        break;
    case WAY_STOPPED:
        end->reason = CODE_STOPPED;
        break;
    default:
        end->reason = CODE_CRASHED;
        describe_fault(&p->fault, end->what, sizeof end->what);
        describe_place(code, p->fault.instruction, end->where, sizeof end->where);
    }
    p->code = NULL;

    pthread_mutex_lock(&t->mutex);
    p->running = false;
    /* The stop came as the program was returning. A crash is still told. */
    if (atomic_exchange(&p->stopping, false) && end->reason == CODE_FINISHED)
        *end = (CodeEnd){ .reason = CODE_STOPPED };
    pthread_mutex_unlock(&t->mutex);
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
