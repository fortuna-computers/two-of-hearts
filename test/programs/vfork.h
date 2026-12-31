/* The trial of vfork (8.1): a small library that does it with process_start, for vfork.c only. The parent's own
 * thread runs the child's lines, on the parent's stack, until execv or _exit; then vfork returns again. So a
 * variable that those lines change stays changed, and they must not return from the function that called vfork.
 * Everything here gives -1 after an error, with the kernel's in last_error. */
#ifndef VFORK_H
#define VFORK_H

#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define DESCRIPTORS 16
#define FOLDER_SIZE 128
#define INVENTED_FIRST 1000000000 /* the numbers of children that never were a program */

int vfork(void) __attribute__((returns_twice)); /* explicit: don't count on GCC knowing the name */
int execv(const char *path, char *const args[]); /* only in the child's lines */
_Noreturn void _exit(int result);
int waitpid(int number, int *result, int options); /* a child not waited for yet; options: 0 only */
int dup2(int from, int to);
int close(int descriptor);
int chdir(const char *folder); /* a whole path; whether it exists isn't checked */

static Error last_error;

static inline int failed(Error e)
{
    last_error = e;
    return -1;
}

/* ---- The jump ---- */

/* Copies the registers that a function must keep, with the stack and the place to return to. Called by vfork,
 * with what it returns. */
typedef struct Saved Saved;
int vfork_begin(const Saved *registers);

/* Puts them back, so that vfork returns once more, with this. */
_Noreturn void vfork_jump(const Saved *registers, int result);

#if defined(__riscv)

struct Saved {
    long whole[14]; /* ra, sp, s0-s11 */
    float decimal[12]; /* fs0-fs11 */
};
_Static_assert(sizeof(Saved) == 104 && sizeof(long) == 4, "as in the assembly");

__asm__(
    ".pushsection .text\n"
    ".hidden vfork, vfork_jump\n"
    ".globl vfork, vfork_jump\n"
    ".type vfork, @function\n"
    "vfork:\n"
    "    addi sp, sp, -112\n"
    "    sw ra, 0(sp)\n"
    "    addi t0, sp, 112\n"
    "    sw t0, 4(sp)\n"
    "    sw s0, 8(sp)\n"
    "    sw s1, 12(sp)\n"
    "    sw s2, 16(sp)\n"
    "    sw s3, 20(sp)\n"
    "    sw s4, 24(sp)\n"
    "    sw s5, 28(sp)\n"
    "    sw s6, 32(sp)\n"
    "    sw s7, 36(sp)\n"
    "    sw s8, 40(sp)\n"
    "    sw s9, 44(sp)\n"
    "    sw s10, 48(sp)\n"
    "    sw s11, 52(sp)\n"
    "    fsw fs0, 56(sp)\n"
    "    fsw fs1, 60(sp)\n"
    "    fsw fs2, 64(sp)\n"
    "    fsw fs3, 68(sp)\n"
    "    fsw fs4, 72(sp)\n"
    "    fsw fs5, 76(sp)\n"
    "    fsw fs6, 80(sp)\n"
    "    fsw fs7, 84(sp)\n"
    "    fsw fs8, 88(sp)\n"
    "    fsw fs9, 92(sp)\n"
    "    fsw fs10, 96(sp)\n"
    "    fsw fs11, 100(sp)\n"
    "    mv a0, sp\n"
    "    call vfork_begin\n"
    "    lw ra, 0(sp)\n"
    "    addi sp, sp, 112\n"
    "    ret\n"
    ".size vfork, . - vfork\n"
    ".type vfork_jump, @function\n"
    "vfork_jump:\n"
    "    lw ra, 0(a0)\n"
    "    lw sp, 4(a0)\n"
    "    lw s0, 8(a0)\n"
    "    lw s1, 12(a0)\n"
    "    lw s2, 16(a0)\n"
    "    lw s3, 20(a0)\n"
    "    lw s4, 24(a0)\n"
    "    lw s5, 28(a0)\n"
    "    lw s6, 32(a0)\n"
    "    lw s7, 36(a0)\n"
    "    lw s8, 40(a0)\n"
    "    lw s9, 44(a0)\n"
    "    lw s10, 48(a0)\n"
    "    lw s11, 52(a0)\n"
    "    flw fs0, 56(a0)\n"
    "    flw fs1, 60(a0)\n"
    "    flw fs2, 64(a0)\n"
    "    flw fs3, 68(a0)\n"
    "    flw fs4, 72(a0)\n"
    "    flw fs5, 76(a0)\n"
    "    flw fs6, 80(a0)\n"
    "    flw fs7, 84(a0)\n"
    "    flw fs8, 88(a0)\n"
    "    flw fs9, 92(a0)\n"
    "    flw fs10, 96(a0)\n"
    "    flw fs11, 100(a0)\n"
    "    mv a0, a1\n"
    "    ret\n"
    ".size vfork_jump, . - vfork_jump\n"
    ".popsection\n");

#elif defined(__aarch64__)

struct Saved {
    long whole[13]; /* x19-x30, sp */
    double decimal[8]; /* d8-d15 */
};
_Static_assert(sizeof(Saved) == 168, "as in the assembly");

__asm__(
    ".pushsection .text\n"
    ".hidden vfork, vfork_jump\n"
    ".globl vfork, vfork_jump\n"
    ".type vfork, %function\n"
    "vfork:\n"
    "    mov x9, sp\n"
    "    sub sp, sp, #176\n"
    "    stp x19, x20, [sp]\n"
    "    stp x21, x22, [sp, #16]\n"
    "    stp x23, x24, [sp, #32]\n"
    "    stp x25, x26, [sp, #48]\n"
    "    stp x27, x28, [sp, #64]\n"
    "    stp x29, x30, [sp, #80]\n"
    "    str x9, [sp, #96]\n"
    "    stp d8, d9, [sp, #104]\n"
    "    stp d10, d11, [sp, #120]\n"
    "    stp d12, d13, [sp, #136]\n"
    "    stp d14, d15, [sp, #152]\n"
    "    mov x0, sp\n"
    "    bl vfork_begin\n"
    "    ldr x30, [sp, #88]\n"
    "    add sp, sp, #176\n"
    "    ret\n"
    ".size vfork, . - vfork\n"
    ".type vfork_jump, %function\n"
    "vfork_jump:\n"
    "    ldp x19, x20, [x0]\n"
    "    ldp x21, x22, [x0, #16]\n"
    "    ldp x23, x24, [x0, #32]\n"
    "    ldp x25, x26, [x0, #48]\n"
    "    ldp x27, x28, [x0, #64]\n"
    "    ldp x29, x30, [x0, #80]\n"
    "    ldr x9, [x0, #96]\n"
    "    ldp d8, d9, [x0, #104]\n"
    "    ldp d10, d11, [x0, #120]\n"
    "    ldp d12, d13, [x0, #136]\n"
    "    ldp d14, d15, [x0, #152]\n"
    "    mov sp, x9\n"
    "    mov w0, w1\n"
    "    ret\n"
    ".size vfork_jump, . - vfork_jump\n"
    ".popsection\n");

#elif defined(__x86_64__)

struct Saved {
    long whole[8]; /* rbx, rbp, r12-r15, rsp, and where to return: the next call writes over its place */
};
_Static_assert(sizeof(Saved) == 64, "as in the assembly");

__asm__(
    ".pushsection .text\n"
    ".hidden vfork, vfork_jump\n"
    ".globl vfork, vfork_jump\n"
    ".type vfork, @function\n"
    "vfork:\n"
    "    movq (%rsp), %rdx\n"
    "    leaq 8(%rsp), %rax\n"
    "    subq $72, %rsp\n" /* 8 more than needed, to align it for the call */
    "    movq %rbx, (%rsp)\n"
    "    movq %rbp, 8(%rsp)\n"
    "    movq %r12, 16(%rsp)\n"
    "    movq %r13, 24(%rsp)\n"
    "    movq %r14, 32(%rsp)\n"
    "    movq %r15, 40(%rsp)\n"
    "    movq %rax, 48(%rsp)\n"
    "    movq %rdx, 56(%rsp)\n"
    "    movq %rsp, %rdi\n"
    "    call vfork_begin\n"
    "    addq $72, %rsp\n"
    "    ret\n"
    ".size vfork, . - vfork\n"
    ".type vfork_jump, @function\n"
    "vfork_jump:\n"
    "    movl %esi, %eax\n"
    "    movq (%rdi), %rbx\n"
    "    movq 8(%rdi), %rbp\n"
    "    movq 16(%rdi), %r12\n"
    "    movq 24(%rdi), %r13\n"
    "    movq 32(%rdi), %r14\n"
    "    movq 40(%rdi), %r15\n"
    "    movq 48(%rdi), %rsp\n"
    "    jmp *56(%rdi)\n"
    ".size vfork_jump, . - vfork_jump\n"
    ".popsection\n");

#else
#error "vfork: the jump isn't written for this processor"
#endif

/* ---- Descriptors ---- */

/* Several numbers may share one, in the parent and in the child. */
typedef struct {
    Stream *stream;
    int users; /* 0: free */
} Opened;

typedef struct {
    Opened *opened[DESCRIPTORS];
    char folder[FOLDER_SIZE];
} Files;

static const char *const labels[DESCRIPTORS] = {
    "input", "output", "error", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15",
};

static struct {
    bool ready;
    bool in_child; /* its lines are running */
    Saved registers;
    Files parent, child;
    Opened pool[2 * DESCRIPTORS]; /* enough for both, if they share nothing */
} own;

static inline Opened *opened_new(Stream *stream)
{
    Opened *o = own.pool;

    while (o->users > 0)
        o++;
    *o = (Opened){ stream, 1 };
    return o;
}

/* Of whose lines are running. */
static inline Files *files_now(void)
{
    if (!own.ready) {
        const char *folder = process_own()->folder;
        size_t size = 0;
        Stream *stream;

        while (folder[size])
            size++;
        if (size < FOLDER_SIZE)
            memcpy(own.parent.folder, folder, size + 1);
        else
            program_exit(98); /* a limit of the trial */
        for (int i = 0; i < 3; i++)
            if (get_inherited_stream(labels[i], &stream) == OK)
                own.parent.opened[i] = opened_new(stream);
        own.ready = true;
    }
    return own.in_child ? &own.child : &own.parent;
}

static inline Opened **place_of(int descriptor)
{
    return descriptor >= 0 && descriptor < DESCRIPTORS ? &files_now()->opened[descriptor] : NULL;
}

static inline Error let_go(Opened **place)
{
    Opened *o = *place;

    *place = NULL;
    return o && --o->users == 0 ? stream_close(o->stream) : OK;
}

/* Not in POSIX: NULL if it isn't open. */
static inline Stream *stream_of(int descriptor)
{
    Opened **place = place_of(descriptor);

    return place && *place ? (*place)->stream : NULL;
}

/* As open in POSIX, with the kernel's OPEN_READ and so on: the lowest free number. Never inside its caller, as
 * in a real library: with -O2 GCC would warn that vfork may change its variables. */
__attribute__((noinline)) static int open_path(const char *path, unsigned how)
{
    Files *files = files_now();
    Stream *stream;

    for (int i = 0; i < DESCRIPTORS; i++) {
        if (files->opened[i])
            continue;
        Error e = stream_open(path, how, &stream, FOREVER);
        if (e != OK)
            return failed(e);
        files->opened[i] = opened_new(stream);
        return i;
    }
    return failed(ERROR_TOO_MANY_OPEN);
}

int dup2(int from, int to)
{
    Opened **source = place_of(from), **target = place_of(to);

    if (!source || !*source || !target)
        return failed(ERROR_BAD_REQUEST);
    if (from == to)
        return to;
    let_go(target);
    *target = *source;
    (*target)->users++;
    return to;
}

int close(int descriptor)
{
    Opened **place = place_of(descriptor);

    if (!place || !*place)
        return failed(ERROR_BAD_REQUEST);
    Error e = let_go(place);
    return e == OK ? 0 : failed(e);
}

int chdir(const char *folder)
{
    size_t size = 0;

    while (folder[size])
        size++;
    if (folder[0] != '/' || size >= FOLDER_SIZE)
        return failed(ERROR_BAD_REQUEST);
    memcpy(files_now()->folder, folder, size + 1);
    return 0;
}

/* ---- Waiting ---- */

/* Children that ended and that nobody has waited for yet. */
static struct {
    int number; /* 0: a free place */
    int result;
} ended[DESCRIPTORS];

static inline int find_ended(int number)
{
    for (int i = 0; i < DESCRIPTORS; i++)
        if (ended[i].number == number)
            return i;
    return -1;
}

static inline int read_number(const char **text)
{
    int number = 0;

    while (**text >= '0' && **text <= '9')
        number = number * 10 + *(*text)++ - '0';
    return number;
}

/* The next message about a child. Its result is -1 if it crashed or was stopped. */
static inline Error next_ended(int *number, int *result)
{
    static Stream *signals;
    char text[65];
    size_t got;

    if (!signals) {
        char path[40] = "/proc/";
        size_t size = 6, digits = 1;

        for (int rest = process_own()->number / 10; rest; rest /= 10)
            digits++;
        for (int i = (int)digits - 1, rest = process_own()->number; i >= 0; i--, rest /= 10)
            path[size + (size_t)i] = (char)('0' + rest % 10);
        memcpy(path + size + digits, "/signals", sizeof "/signals");
        Error e = stream_open(path, OPEN_READ, &signals, 0);
        if (e != OK)
            return e;
    }
    for (;;) {
        Error e = stream_read(signals, text, sizeof text - 1, &got, FOREVER);
        if (e != OK)
            return e;
        text[got] = '\0';
        /* Since signals is open, "stop" only asks. Outside of waitpid nobody hears it. */
        if (got == 4 && memcmp(text, "stop", 4) == 0)
            program_exit(97);
        if (got > 6 && memcmp(text, "ended ", 6) == 0) {
            const char *rest = text + 6;

            *number = read_number(&rest);
            if (*rest == ' ')
                rest++;
            *result = *rest >= '0' && *rest <= '9' ? read_number(&rest) : -1;
            return OK;
        }
    }
}

int waitpid(int number, int *result, int options)
{
    int place;

    /* A child has no children. */
    if (number <= 0 || options != 0 || own.in_child)
        return failed(ERROR_BAD_REQUEST);
    while ((place = find_ended(number)) < 0) {
        int free = find_ended(0), other, other_result;

        if (number >= INVENTED_FIRST)
            return failed(ERROR_NOT_FOUND);
        if (free < 0)
            return failed(ERROR_NO_MEMORY);
        Error e = next_ended(&other, &other_result);
        if (e != OK)
            return failed(e);
        ended[free].number = other;
        ended[free].result = other_result;
    }
    if (result)
        *result = ended[place].result;
    ended[place].number = 0;
    return number;
}

/* ---- vfork ---- */

__attribute__((used)) int vfork_begin(const Saved *registers)
{
    Files *files = files_now();

    if (own.in_child)
        return failed(ERROR_BAD_REQUEST);
    if (find_ended(0) < 0)
        return failed(ERROR_NO_MEMORY); /* no room for the result, if the child calls _exit */
    own.registers = *registers;
    own.child = *files;
    for (int i = 0; i < DESCRIPTORS; i++)
        if (own.child.opened[i])
            own.child.opened[i]->users++;
    own.in_child = true;
    return 0;
}

static _Noreturn inline void back_to_parent(int number)
{
    for (int i = 0; i < DESCRIPTORS; i++)
        let_go(&own.child.opened[i]);
    own.in_child = false;
    vfork_jump(&own.registers, number);
}

int execv(const char *path, char *const args[])
{
    InheritedResource resources[DESCRIPTORS];
    int count = 0, number;

    if (!own.in_child)
        return failed(ERROR_NOT_SUPPORTED); /* that is process_replace */
    for (int i = 0; i < DESCRIPTORS; i++)
        if (own.child.opened[i])
            resources[count++] = (InheritedResource){ labels[i], HANDLE(own.child.opened[i]->stream) };
    Error e = process_start(&(ProcessDescription){ .path = path, .args = (const char **)args,
                                                   .env = (const char **)process_own()->env,
                                                   .folder = own.child.folder, .resources = resources,
                                                   .resource_count = count },
                            &number);
    if (e != OK)
        return failed(e);
    back_to_parent(number);
}

_Noreturn void _exit(int result)
{
    static int invented;

    if (!own.in_child)
        program_exit(result);
    int place = find_ended(0), number = INVENTED_FIRST + invented++;
    ended[place].number = number;
    ended[place].result = result;
    back_to_parent(number);
}

#endif
