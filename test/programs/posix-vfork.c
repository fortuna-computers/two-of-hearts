/* vfork of posix.1, compared with Linux (posix-compare.h). Compiled with -O2, in which the compiler keeps the most in
 * registers. Without arguments: all that is compared. With a letter: what only we have. */
#ifndef ON_LINUX
#include "posix-vfork-linux.h"
#define ITSELF "/tmp/posix-vfork.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#define NOINLINE __attribute__((noinline))
#define INVENTED_FIRST 1000000000

/* In the child's lines: then vfork's caller sees the line as the result. */
#define CHILD_MUST(condition)               \
    do {                                    \
        if (!(condition))                   \
            _exit(__LINE__ % 200 + 50);     \
    } while (0)

static char *const say_args[] = { "child", "say", NULL };
static char *const exit_9[] = { "child", "exit", "9", NULL };

static int make_out(void)
{
    const int file = open("out", O_WRONLY | O_CREAT | O_TRUNC, 0644);

    MUST(file >= 0);
    return file;
}

/* ---- What the lines do to the descriptors and the folder ---- */

static void redirect(void)
{
    const int old = dup(1), file = make_out();
    pid_t child = vfork();

    if (child == 0) {
        CHILD_MUST(dup2(file, 1) == 1 && close(file) == 0 && close(old) == 0);
        execv(CHILD, say_args);
        _exit(127);
    }
    MUST(child > 0 && child != getpid());
    SAY("say >out: %s", end_of(child));
    SAY("say >out: %s", text_of("out"));
    CALL(close(file)); /* open here all the time */
    CALL(close(old));
    SAY("again: %s", end_of(child));
}

static void close_and_open(void)
{
    const int file = make_out();
    pid_t child = vfork();

    if (child == 0) {
        CHILD_MUST(mkdir("inside", 0755) == 0 && chdir("inside") == 0);
        CHILD_MUST(close(0) == 0 && close(0) == -1 && errno == EBADF && open("new", O_CREAT | O_RDWR, 0644) == 0);
        CHILD_MUST(dup2(0, 7) == 7 && dup2(file, 1) == 1 && fcntl(file, F_SETFD, FD_CLOEXEC) == 0);
        execv("../child", say_args);
        _exit(127);
    }
    SAY("another folder: %s", end_of(child));
    SAY("another folder: %s", text_of("out"));
    CALL(access("inside", F_OK));
    CALL(fcntl(7, F_GETFD));
    CALL(fcntl(0, F_GETFD));
    CALL(fcntl(file, F_GETFD)); /* the mark is the number's */
    CALL(unlink("inside/new"));
    CALL(rmdir("inside"));
    CALL(close(file));
}

/* What is open is shared, with its position. */
static void shared_position(void)
{
    const int file = make_out();

    MUST(write(file, "parent ", 7) == 7);

    pid_t child = vfork();

    if (child == 0) {
        CHILD_MUST(write(file, "lines ", 6) == 6 && dup2(file, 1) == 1 && close(file) == 0);
        execv(CHILD, say_args);
        _exit(127);
    }
    SAY("one position: %s", end_of(child));
    MUST(write(file, "end", 3) == 3 && close(file) == 0);
    SAY("one position: %s", text_of("out"));
}

/* ---- How they end ---- */

static void ends(void)
{
    pid_t child = vfork();

    if (child == 0)
        _exit(3);
    SAY("only _exit: %s", end_of(child));
    SAY("once: %s", end_of(child));

    child = vfork();
    if (child == 0)
        _exit(256 + 4);
    SAY("any: %d", waitpid(-1, NULL, 0) == child);
    CALL(waitpid(-1, NULL, 0));

    child = vfork();
    if (child == 0) {
        execv("./none", say_args);
        _exit(errno == ENOENT ? 127 : 126);
    }
    SAY("not there: %s", end_of(child));

    child = vfork();
    if (child == 0) {
        execv("./none", say_args);
        execv("/dev/null", say_args);
        execv(CHILD, exit_9);
        _exit(127);
    }
    SAY("the third is there: %s", end_of(child));

    child = vfork();
    if (child == 0) {
        execl(CHILD, "child", "exit", "12", NULL);
        _exit(127);
    }
    SAY("execl: %s", end_of(child));

    child = vfork();
    if (child == 0) {
        execlp("child", "child", "exit", "13", NULL);
        _exit(127);
    }
    SAY("execlp: %s", end_of(child));
}

static void two_at_once(void)
{
    pid_t children[2];

    for (volatile int i = 0; i < 2; i++) {
        children[i] = vfork();
        if (children[i] == 0) {
            execl(CHILD, "child", "exit", i ? "2" : "1", NULL);
            _exit(127);
        }
    }
    SAY("the second: %s", end_of(children[1]));
    SAY("the first: %s", end_of(children[0]));
}

static void groups(void)
{
    pid_t child = vfork();

    if (child == 0) {
        CHILD_MUST(setpgid(0, 0) == 0);
        execv(CHILD, exit_9);
        _exit(127);
    }
    SAY("its own group: %d", getpgid(child) == child && getpgrp() != child);
    SAY("its own group: %d", waitpid(-child, NULL, 0) == child);

    child = vfork();
    if (child == 0) {
        CHILD_MUST(setpgid(0, 0) == 0);
        _exit(1);
    }
    SAY("without exec: %d", waitpid(-child, NULL, 0) == child);
    child = vfork();
    if (child == 0)
        _exit(1);
    SAY("in this one: %d", waitpid(0, NULL, 0) == child);
}

/* ---- The registers and the stack ---- */

/* Never returns to who called it, so nothing but vfork_jump puts back the registers that it changes. */
static NOINLINE void exec_with_other_registers(void)
{
#if defined(__riscv)
    __asm__ volatile("li s1, -1\n li s2, -1\n li s3, -1\n li s4, -1\n li s5, -1\n li s6, -1\n"
                     "li s7, -1\n li s8, -1\n li s9, -1\n li s10, -1\n li s11, -1\n"
                     "fmv.w.x fs0, s1\n fmv.w.x fs1, s1\n fmv.w.x fs2, s1\n fmv.w.x fs3, s1\n"
                     "fmv.w.x fs4, s1\n fmv.w.x fs5, s1\n fmv.w.x fs6, s1\n fmv.w.x fs7, s1\n"
                     "fmv.w.x fs8, s1\n fmv.w.x fs9, s1\n fmv.w.x fs10, s1\n fmv.w.x fs11, s1\n"
                     ::: "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "fs0", "fs1",
                     "fs2", "fs3", "fs4", "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11");
#elif defined(__aarch64__)
    __asm__ volatile("mov x19, #-1\n mov x20, #-1\n mov x21, #-1\n mov x22, #-1\n mov x23, #-1\n"
                     "mov x24, #-1\n mov x25, #-1\n mov x26, #-1\n mov x27, #-1\n mov x28, #-1\n"
                     "fmov d8, x19\n fmov d9, x19\n fmov d10, x19\n fmov d11, x19\n"
                     "fmov d12, x19\n fmov d13, x19\n fmov d14, x19\n fmov d15, x19\n"
                     ::: "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "d8", "d9",
                     "d10", "d11", "d12", "d13", "d14", "d15");
#else
    __asm__ volatile("movq $-1, %%rbx\n movq $-1, %%r12\n movq $-1, %%r13\n movq $-1, %%r14\n"
                     "movq $-1, %%r15\n" ::: "rbx", "r12", "r13", "r14", "r15");
#endif
    execv(CHILD, exit_9);
    _exit(127);
}

static NOINLINE pid_t start_with_other_registers(void)
{
    const pid_t child = vfork();

    if (child == 0)
        exec_with_other_registers();
    return child;
}

/* All of them are needed again after the call, so the compiler keeps in registers what fits there. GCC does
 * that only in a function that doesn't call vfork itself. */
static NOINLINE void keep_registers(volatile const int *whole, volatile const float *decimal)
{
    int a = whole[0] * 3, b = whole[1] * 3, c = whole[2] * 3, d = whole[3] * 3, e = whole[4] * 3,
        f = whole[5] * 3, g = whole[6] * 3, h = whole[7] * 3, i = whole[8] * 3, j = whole[9] * 3,
        k = whole[10] * 3, l = whole[11] * 3;
    float m = decimal[0] * 3, n = decimal[1] * 3, o = decimal[2] * 3, p = decimal[3] * 3,
          q = decimal[4] * 3, r = decimal[5] * 3, s = decimal[6] * 3, t = decimal[7] * 3,
          u = decimal[8] * 3, v = decimal[9] * 3, w = decimal[10] * 3, x = decimal[11] * 3;
    int child = start_with_other_registers();

    MUST(a == 3 && b == 6 && c == 9 && d == 12 && e == 15 && f == 18);
    MUST(g == 21 && h == 24 && i == 27 && j == 30 && k == 33 && l == 36);
    MUST(m == 1.5f && n == 4.5f && o == 7.5f && p == 10.5f && q == 13.5f && r == 16.5f);
    MUST(s == 19.5f && t == 22.5f && u == 25.5f && v == 28.5f && w == 31.5f && x == 34.5f);
    MUST(strcmp(end_of(child), "result 9") == 0);
}

static void variables(void)
{
    volatile int whole[12], changed = 1;
    volatile float decimal[12];

    for (int i = 0; i < 12; i++) {
        whole[i] = i + 1;
        decimal[i] = (float)i + 0.5f;
    }
    keep_registers(whole, decimal);

    /* In the function that calls vfork. */
    int before = whole[4] * 7;
    float before_decimal = decimal[4] * 7;
    int child = vfork();
    if (child == 0) {
        changed = 2;
        exec_with_other_registers();
    }
    MUST(before == 35 && before_decimal == 31.5f && changed == 2);
    MUST(strcmp(end_of(child), "result 9") == 0);
}

static NOINLINE void exec_deep(int file)
{
    volatile char large[4096];

    for (size_t i = 0; i < sizeof large; i++)
        large[i] = (char)0xa5;
    dup2(file, 1);
    execv(CHILD, say_args);
    _exit(large[17] == (char)0xa5 ? 126 : 125);
}

static void stack_below(void)
{
    volatile char mine[64];
    const int file = make_out();

    for (size_t i = 0; i < sizeof mine; i++)
        mine[i] = (char)i;

    const pid_t child = vfork();

    if (child == 0)
        exec_deep(file);
    for (size_t i = 0; i < sizeof mine; i++)
        MUST(mine[i] == (char)i);
    SAY("from deeper: %s", end_of(child));
    MUST(close(file) == 0);
}

static NOINLINE void vfork_deep(int depth)
{
    volatile int mine = depth * 11;

    if (depth > 0) {
        vfork_deep(depth - 1);
        MUST(mine == depth * 11);
        return;
    }

    const pid_t child = vfork();

    if (child == 0) {
        execv(CHILD, exit_9);
        _exit(127);
    }
    MUST(strcmp(end_of(child), "result 9") == 0);
}

static int compare(void)
{
    compare_begin();
    children_begin();
    MUST(setenv("PATH", ".", 1) == 0);
    redirect();
    close_and_open();
    shared_position();
    ends();
    two_at_once();
    groups();
    variables();
    stack_below();
    vfork_deep(10);
    MUST(unlink("out") == 0);
    children_end();
    return compare_end();
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

/* The bytes of this program, as in /proc. */
static int64_t memory_now(void)
{
    int64_t memory = -1;
    char path[40];
    Database *info;

    snprintf(path, sizeof path, "/proc/%d/info", (int)getpid());
    MUST(res2h_db_open(path, OPEN_READ, &info, NULL, 0) == OK);
    MUST(res2h_db_get_int(info, "memory", &memory) == OK && res2h_db_close(info) == OK);
    return memory;
}

/* The place that the next open gets in the kernel's table: a higher one if a handle was lost. */
static int next_place(void)
{
    Stream *stream;

    MUST(res2h_stream_open("/dev/null", OPEN_READ, &stream, 0) == OK && res2h_stream_close(stream) == OK);
    return (int)((uintptr_t)stream & 0xffff);
}

static NOINLINE uintptr_t stack_now(void)
{
    return (uintptr_t)__builtin_frame_address(0);
}

static int many(int times)
{
    volatile int64_t memory = 0;
    volatile int place = 0;
    const uintptr_t stack = stack_now();

    for (volatile int i = 0; i < times; i++) {
        const int file = open("/dev/null", O_RDONLY);
        const pid_t child = vfork();

        if (child == 0) {
            dup2(file, 7);
            execv(i % 4 ? "/tmp/none" : ITSELF, exit_9);
            _exit(127);
        }
        MUST((child >= INVENTED_FIRST) == (i % 4 != 0));
        MUST(strcmp(end_of(child), i % 4 ? "result 127" : "result 9") == 0 && close(file) == 0);
        MUST(stack_now() == stack);
        if (i == 8) { /* all that is kept is there */
            memory = memory_now();
            place = next_place();
        }
    }
    MUST(memory_now() == memory && next_place() == place && fcntl(7, F_GETFD) == -1);
    return 0;
}

/* What Linux allows, or leaves undefined. */
static int inside(void)
{
    const pid_t child = vfork();

    if (child == 0) {
        pid_t other;

        CHILD_MUST(vfork() == -1 && errno == EINVAL && waitpid(-1, NULL, 0) == -1 && errno == ECHILD);
        CHILD_MUST(posix_spawn(&other, ITSELF, NULL, NULL, exit_9, environ) == EINVAL);
        execv(ITSELF, exit_9);
        _exit(127);
    }
    MUST(strcmp(end_of(child), "result 9") == 0);
    return 0;
}

/* The test stops this program in the child's lines. */
static int sleep_in_lines(void)
{
    const int file = open("/dev/null", O_RDONLY);

    if (vfork() == 0) {
        dup2(file, 1);
        b2h_log("waiting");
        for (;;)
            sleep(100);
    }
    return 1;
}

static int only_ours(const char *letter, int times)
{
    MUST(chmod(ITSELF, 0755) == 0);
    switch (*letter) {
    case 'm': return many(times);
    case 'v': return inside();
    case 'z': return sleep_in_lines();
    }
    return 1;
}

#endif

int main(int count, char **args)
{
    if (count > 1 && args[1][0] && args[1][1])
        return child_acts(count, args);
#ifndef ON_LINUX
    if (count > 1 && args[1][0])
        return only_ours(args[1], count > 2 ? atoi(args[2]) : 0);
#endif
    return compare();
}
