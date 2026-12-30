/* Uses vfork as a ported program would, in the way that the letter of the second argument says. Returns 0, or
 * the line of the first thing that wasn't as it should, also of one in the child's lines. */
#include "vfork.h"

#define NEED(condition)       \
    do {                      \
        if (!(condition))     \
            return __LINE__;  \
    } while (0)

/* In the child's lines, whose waitpid then gives the line. */
#define CHILD_NEED(condition) \
    do {                      \
        if (!(condition))     \
            _exit(__LINE__);  \
    } while (0)

#define CHILD "/tmp/vfork-child.prog"
#define OUT "/tmp/out.txt"
#define OLD "/tmp/old.txt"
#define CREATE (OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY)
#define NOINLINE __attribute__((noinline))

static char *const zero[] = { "child", "0", NULL };

static size_t length_of(const char *text)
{
    size_t length = 0;

    while (text[length])
        length++;
    return length;
}

static bool write_to(int descriptor, const char *text)
{
    Stream *stream = stream_of(descriptor);

    return stream && stream_write(stream, text, length_of(text), NULL, FOREVER) == OK;
}

static bool file_is(const char *path, const char *text)
{
    static char content[300];
    size_t got = 0, size = length_of(text);
    Block *block;

    if (block_open(path, OPEN_READ, &block) != OK)
        return false;
    bool same = block_read(block, 0, content, sizeof content, &got) == OK && got == size &&
                memcmp(content, text, size) == 0;
    return block_close(block) == OK && same;
}

/* The result of a child, or -2. */
static int result_of(int child)
{
    int result;

    return waitpid(child, &result, 0) == child ? result : -2;
}

/* ---- The cases ---- */

/* ls > out.txt */
static int redirect(void)
{
    char *const args[] = { "ls", "0", "a b", NULL };
    int old = open_path(OLD, CREATE), file = open_path(OUT, CREATE);

    NEED(old >= 0 && file > old && dup2(old, 1) == 1); /* the old place of "output" */
    NEED(file == 1 || close(old) == 0 || old == 1);
    NEED(write_to(1, "before "));
    file = open_path(OUT, CREATE);
    NEED(file >= 0 && file != 1);
    int child = vfork();
    if (child == 0) {
        CHILD_NEED(dup2(file, 1) == 1 && close(file) == 0);
        execv(CHILD, args);
        _exit(__LINE__);
    }
    NEED(child > 0 && child < INVENTED_FIRST && child != process_own()->number);
    NEED(result_of(child) == 0);
    NEED(write_to(1, "after") && close(1) == 0 && close(file) == 0);
    NEED(file_is(OUT, "ls\n0\na b\n/\noutput\n") || file_is(OUT, "ls\n0\na b\n/\ninput\noutput\n"));
    NEED(file_is(OLD, "before after"));
    return 0;
}

/* vfork, execv with this result, waitpid. Its "output" is OUT. */
static NOINLINE int run_child(char *result)
{
    char *const args[] = { "child", result, NULL };
    int file = open_path(OUT, CREATE);
    int child = vfork();

    if (child == 0) {
        CHILD_NEED(dup2(file, 1) == 1);
        execv(CHILD, args);
        _exit(1000);
    }
    close(file);
    return child > 0 && child < INVENTED_FIRST ? result_of(child) : -3;
}

static int results(void)
{
    NEED(run_child("0") == 0 && run_child("7") == 7 && run_child("255") == 255);
    NEED(waitpid(5, NULL, 1) == -1 && waitpid(0, NULL, 0) == -1);
    return 0;
}

/* What the child's lines close and open is only the child's. */
static int close_and_open(void)
{
    static Stream *only_child;
    int out = open_path(OUT, CREATE);

    NEED(out == 0 && dup2(out, 1) == 1 && dup2(out, 2) == 2);
    int child = vfork();
    if (child == 0) {
        CHILD_NEED(close(1) == 0 && close(1) == -1);
        execv(CHILD, zero);
        _exit(__LINE__);
    }
    NEED(result_of(child) == 100); /* it had no "output" */

    child = vfork();
    if (child == 0) {
        CHILD_NEED(close(0) == 0 && chdir("/tmp") == 0 && chdir("tmp") == -1);
        CHILD_NEED(open_path(OLD, CREATE) == 0 && dup2(0, 3) == 3 && close(0) == 0);
        only_child = stream_of(3);
        execv(CHILD, zero);
        _exit(__LINE__);
    }
    NEED(result_of(child) == 0);
    NEED(stream_of(0) && stream_of(0) == stream_of(1) && stream_of(1) == stream_of(2) && !stream_of(3));
    NEED(only_child && stream_write(only_child, "x", 1, NULL, 0) == ERROR_BAD_REQUEST);
    NEED(file_is(OUT, "child\n0\n/tmp\noutput\nerror\n3\n"));

    /* The parent's folder is the old one. */
    NEED(close(1) == 0 && close(2) == 0 && close(0) == 0);
    NEED(run_child("0") == 0 && file_is(OUT, "child\n0\n/\ninput\noutput\n"));
    return 0;
}

static int shared_stream(void)
{
    int file = open_path(OUT, CREATE);

    NEED(file == 0 && write_to(file, "parent\n"));
    int child = vfork();
    if (child == 0) {
        CHILD_NEED(dup2(file, 1) == 1 && dup2(file, 2) == 2 && close(file) == 0);
        execv(CHILD, zero);
        _exit(__LINE__);
    }
    NEED(result_of(child) == 0 && write_to(file, "end") && close(file) == 0);
    NEED(file_is(OUT, "parent\nchild\n0\n/\noutput\nerror\nend"));
    return 0;
}

static int failed_exec(void)
{
    int file = open_path(OUT, CREATE);

    NEED(file == 0 && dup2(file, 2) == 2);
    int child = vfork();
    if (child == 0) {
        close(2);
        dup2(file, 1);
        CHILD_NEED(execv("/tmp/none", zero) == -1 && last_error == ERROR_FILE_NOT_FOUND);
        _exit(127);
    }
    NEED(child >= INVENTED_FIRST && result_of(child) == 127);
    NEED(waitpid(child, NULL, 0) == -1); /* only once */
    NEED(stream_of(0) && stream_of(2) == stream_of(0) && !stream_of(1));

    child = vfork();
    if (child == 0) {
        dup2(file, 1);
        execv("/tmp/none", zero);
        execv(OUT, zero); /* not a program */
        execv(CHILD, zero);
        _exit(127);
    }
    NEED(child > 0 && child < INVENTED_FIRST && result_of(child) == 0);
    NEED(file_is(OUT, "child\n0\n/\ninput\noutput\nerror\n"));
    NEED(execv(CHILD, zero) == -1); /* outside of a child */
    return 0;
}

static int only_exit(void)
{
    int child = vfork();

    if (child == 0)
        _exit(3);
    NEED(child >= INVENTED_FIRST && result_of(child) == 3);
    return 0;
}

static int inside_child(void)
{
    int file = open_path(OUT, CREATE);
    int child = vfork();

    if (child == 0) {
        CHILD_NEED(vfork() == -1 && last_error == ERROR_BAD_REQUEST);
        CHILD_NEED(waitpid(1, NULL, 0) == -1);
        dup2(file, 1);
        execv(CHILD, zero);
        _exit(__LINE__);
    }
    NEED(child > 0 && child < INVENTED_FIRST && result_of(child) == 0);
    return 0;
}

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
    execv(CHILD, zero);
    _exit(__LINE__);
}

static NOINLINE int start_with_other_registers(void)
{
    int child = vfork();

    if (child == 0)
        exec_with_other_registers();
    return child;
}

/* All of them are needed again after the call, so the compiler keeps in registers what fits there. GCC does
 * that only in a function that doesn't call vfork itself. */
static NOINLINE int keep_registers(volatile const int *whole, volatile const float *decimal)
{
    int a = whole[0] * 3, b = whole[1] * 3, c = whole[2] * 3, d = whole[3] * 3, e = whole[4] * 3,
        f = whole[5] * 3, g = whole[6] * 3, h = whole[7] * 3, i = whole[8] * 3, j = whole[9] * 3,
        k = whole[10] * 3, l = whole[11] * 3;
    float m = decimal[0] * 3, n = decimal[1] * 3, o = decimal[2] * 3, p = decimal[3] * 3,
          q = decimal[4] * 3, r = decimal[5] * 3, s = decimal[6] * 3, t = decimal[7] * 3,
          u = decimal[8] * 3, v = decimal[9] * 3, w = decimal[10] * 3, x = decimal[11] * 3;
    int child = start_with_other_registers();

    NEED(a == 3 && b == 6 && c == 9 && d == 12 && e == 15 && f == 18);
    NEED(g == 21 && h == 24 && i == 27 && j == 30 && k == 33 && l == 36);
    NEED(m == 1.5f && n == 4.5f && o == 7.5f && p == 10.5f && q == 13.5f && r == 16.5f);
    NEED(s == 19.5f && t == 22.5f && u == 25.5f && v == 28.5f && w == 31.5f && x == 34.5f);
    NEED(child > 0 && child < INVENTED_FIRST && result_of(child) == 100);
    return 0;
}

static int variables(void)
{
    volatile int whole[12], changed = 1;
    volatile float decimal[12];

    for (int i = 0; i < 12; i++) {
        whole[i] = i + 1;
        decimal[i] = (float)i + 0.5f;
    }
    int line = keep_registers(whole, decimal);
    NEED(line == 0);

    /* In the function that calls vfork. */
    int before = whole[4] * 7;
    float before_decimal = decimal[4] * 7;
    int child = vfork();
    if (child == 0) {
        changed = 2;
        exec_with_other_registers();
    }
    NEED(before == 35 && before_decimal == 31.5f && changed == 2);
    NEED(child > 0 && result_of(child) == 100);
    return 0;
}

static NOINLINE void exec_deep(int file)
{
    volatile char large[4096];

    for (size_t i = 0; i < sizeof large; i++)
        large[i] = (char)0xa5;
    dup2(file, 1);
    execv(CHILD, zero);
    _exit(large[17] == (char)0xa5 ? 126 : 125);
}

static int stack_below(void)
{
    volatile char mine[64];
    int file = open_path(OUT, CREATE);

    for (size_t i = 0; i < sizeof mine; i++)
        mine[i] = (char)i;
    int child = vfork();
    if (child == 0)
        exec_deep(file);
    for (size_t i = 0; i < sizeof mine; i++)
        NEED(mine[i] == (char)i);
    NEED(child > 0 && child < INVENTED_FIRST && result_of(child) == 0);
    NEED(file_is(OUT, "child\n0\n/\ninput\noutput\n"));
    return 0;
}

static NOINLINE int vfork_deep(int depth)
{
    volatile int mine = depth * 11;
    int line;

    if (depth == 0)
        return run_child("9") == 9 ? 0 : __LINE__;
    line = vfork_deep(depth - 1);
    NEED(mine == depth * 11);
    return line;
}

static NOINLINE uintptr_t stack_now(void)
{
    return (uintptr_t)__builtin_frame_address(0);
}

/* The bytes of this program, as in /proc. */
static int64_t memory_now(void)
{
    char path[40] = "/proc/";
    int64_t memory = -1;
    int number = process_own()->number, digits = 1;
    Database *db;

    for (int rest = number / 10; rest; rest /= 10)
        digits++;
    memcpy(path + 6 + digits, "/info", sizeof "/info");
    for (; digits > 0; number /= 10)
        path[6 + --digits] = (char)('0' + number % 10);
    if (db_open(path, OPEN_READ, &db, NULL, 0) == OK) {
        db_get_int(db, "memory", &memory);
        db_close(db);
    }
    return memory;
}

/* The place that the next open gets in the kernel's table: a higher one if a handle was lost. */
static int next_place(void)
{
    Stream *stream = NULL;

    if (stream_open(OUT, OPEN_READ, &stream, 0) != OK)
        return -1;
    stream_close(stream);
    return (int)((uintptr_t)stream & 0xffff);
}

static int many(int times)
{
    int line = vfork_deep(10);

    NEED(line == 0);
    int64_t memory = memory_now();
    int place = next_place();
    uintptr_t stack = stack_now();
    NEED(memory > 0 && place > 0);
    for (int i = 0; i < times; i++) {
        if (i % 2) {
            NEED(run_child("5") == 5);
        } else {
            int file = open_path(OUT, OPEN_READ);
            int child = vfork();

            if (child == 0) {
                dup2(file, 7);
                execv("/tmp/none", zero);
                _exit(127);
            }
            NEED(child >= INVENTED_FIRST && result_of(child) == 127 && close(file) == 0);
        }
        NEED(stack_now() == stack);
    }
    NEED(memory_now() == memory && next_place() == place);
    for (int i = 0; i < DESCRIPTORS; i++)
        NEED(!stream_of(i));
    for (int i = 0; i < 2 * DESCRIPTORS; i++)
        NEED(own.pool[i].users == 0);
    return 0;
}

static int two_at_once(void)
{
    char *const args[2][3] = { { "first", "1", NULL }, { "second", "2", NULL } };
    int children[2];
    int file = open_path(OUT, CREATE);

    NEED(file == 0 && dup2(file, 1) == 1);
    for (volatile int i = 0; i < 2; i++) {
        children[i] = vfork();
        if (children[i] == 0) {
            execv(CHILD, args[i]);
            _exit(127);
        }
    }
    NEED(children[0] != children[1] && children[0] > 0 && children[1] > 0);
    NEED(result_of(children[1]) == 2 && result_of(children[0]) == 1);
    return 0;
}

/* The test stops this program while the child's lines sleep. */
static int sleep_in_child(void)
{
    int file = open_path(OUT, CREATE);

    if (vfork() == 0) {
        dup2(file, 1);
        open_path(OLD, CREATE);
        LOG("waiting");
        sleep_ms(FOREVER);
    }
    return __LINE__;
}

/* The descriptors 0, 1 and 2 are those that it inherits: starts itself again, with "output" and "error". */
static int inherit(const char *path)
{
    char *const args[] = { "vfork", "I", (char *)path, "", NULL };
    int file = open_path(OUT, CREATE);

    int child = vfork();
    if (child == 0) {
        CHILD_NEED(dup2(file, 1) == 1 && dup2(file, 2) == 2 && close(file) == 0);
        execv(path, args);
        _exit(__LINE__);
    }
    NEED(result_of(child) == 0 && file_is(OUT, "mine\nchild\n0\n/\noutput\nerror\n"));
    return 0;
}

static int inherited(void)
{
    NEED(!stream_of(0) && stream_of(2) && write_to(1, "mine\n"));
    int child = vfork();
    if (child == 0) {
        execv(CHILD, zero);
        _exit(127);
    }
    NEED(child < INVENTED_FIRST);
    return result_of(child);
}

/* Only for the time: the same work with vfork and with a plain process_start. */
static int speed(bool with_vfork, int times)
{
    int file = open_path(OUT, CREATE);

    NEED(file == 0 && dup2(file, 1) == 1 && close(0) == 0);
    for (volatile int i = 0; i < times; i++) {
        int child;

        if (with_vfork) {
            child = vfork();
            if (child == 0) {
                execv(CHILD, zero);
                _exit(127);
            }
        } else {
            NEED(process_start(&(ProcessDescription){
                                   .path = CHILD, .args = (const char **)zero, .folder = "/",
                                   .resources = &(InheritedResource){ "output", HANDLE(stream_of(1)) },
                                   .resource_count = 1 },
                               &child) == OK);
        }
        NEED(result_of(child) == 0);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return __LINE__;
    const char *number = argv[2];

    switch (argv[1][0]) {
    case 'r': return redirect();
    case 'n': return results();
    case 'c': return close_and_open();
    case 's': return shared_stream();
    case 'f': return failed_exec();
    case 'e': return only_exit();
    case 'v': return inside_child();
    case 'k': return variables();
    case 'b': return stack_below();
    case 'm': return many(read_number(&number));
    case 't': return two_at_once();
    case 'z': return sleep_in_child();
    case 'i': return inherit(argv[2]);
    case 'I': return inherited();
    case 'V': return speed(true, read_number(&number));
    case 'P': return speed(false, read_number(&number));
    }
    return __LINE__;
}
