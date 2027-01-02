/* Several threads, in the way that the letter of the second argument says. The third is the path of a file, and
 * the fourth says more. Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#include <stdatomic.h>
#include <string.h> /* gcc-calls.c has these functions */

#ifdef __aarch64__ /* or GCC calls functions of its library, which programs don't have */
#pragma GCC target("no-outline-atomics")
#endif

#define BAD ((void *)8)
#define PIPE "/shared/pipe"
#define SMALL 4096

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* For a thread, which has no result: the first line that was wrong. */
static atomic_int wrong;
#define NEED_HERE(condition)                                            \
    do {                                                                \
        int none = 0;                                                   \
        if (!(condition))                                               \
            atomic_compare_exchange_strong(&wrong, &none, __LINE__);    \
    } while (0)

static const char *path;
static atomic_int finished;

static void wait_finished(int count)
{
    while (atomic_load(&finished) < count)
        sleep_ms(1);
}

/* /proc/12, and what is in it. */
static const char *own_path(const char *inside)
{
    static char text[40];
    char digits[12];
    size_t count = 0, size = sizeof "/proc/" - 1;

    for (int rest = process_own()->number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    memcpy(text, "/proc/", size);
    while (count)
        text[size++] = digits[--count];
    do
        text[size++] = *inside;
    while (*inside++);
    return text;
}

static int number_in(const char *text)
{
    int number = 0;

    while (*text)
        number = number * 10 + *text++ - '0';
    return number;
}

/* ---- Starting ---- */

/* data: where thread_start writes the number. */
static void check_number(void *data)
{
    const int *number = data;

    NEED_HERE(*number > 1 && *number == thread_number());
    atomic_fetch_add(&finished, 1);
}

static void set_to_7(void *data)
{
    *(atomic_int *)data = 7;
}

static atomic_int global;

/* rounds times as many threads at once. */
static int start_many(int at_once, int rounds)
{
    int numbers[64], last = 1;
    atomic_int local = 0;
    Block *b;
    void *memory;

    NEED(thread_number() == 1);
    for (int round = 0; round < rounds; round++) {
        atomic_store(&finished, 0);
        for (int i = 0; i < at_once; i++) {
            Error e = thread_start("numbered", check_number, &numbers[i], SMALL, &numbers[i]);

            /* Those that have finished may not be gone yet. */
            for (int tries = 0; e == ERROR_NO_MEMORY && tries < 2000; tries++) {
                sleep_ms(1);
                e = thread_start("numbered", check_number, &numbers[i], SMALL, &numbers[i]);
            }
            NEED(e == OK && numbers[i] == last + 1);
            last = numbers[i];
        }
        wait_finished(at_once);
    }
    NEED(thread_start(NULL, set_to_7, &local, 0, NULL) == OK);
    NEED(thread_start("global", set_to_7, &global, 5000, NULL) == OK);
    while (atomic_load(&local) != 7 || atomic_load(&global) != 7)
        sleep_ms(1);
    NEED(block_open("/shared/block", OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
    NEED(thread_start("mapped", set_to_7, memory, SMALL, NULL) == OK);
    while (atomic_load((atomic_int *)memory) != 7)
        sleep_ms(1);
    return atomic_load(&wrong);
}

static int errors(void)
{
    int number = 5;

    NEED(thread_start("a", set_to_7, &global, SMALL - 1, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start("a", set_to_7, &global, 1024 * 1024 + 1, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start("a", set_to_7, &global, (size_t)-1, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start("a", NULL, &global, 0, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start("a name of 32 bytes, one too many", set_to_7, &global, 0, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start("\xff", set_to_7, &global, 0, &number) == ERROR_BAD_REQUEST);
    NEED(number == 5);
    NEED(thread_start("a name of 31 bytes, still right", set_to_7, &global, 1024 * 1024, &number) == OK);
    NEED(number == 2);
    return 0;
}

static _Alignas(16) char given[2 * SMALL]; /* for stacks */

static int64_t own_memory(void)
{
    Database *db;
    int64_t memory = 0;

    if (db_open(own_path("/info"), OPEN_READ, &db, NULL, 0) == OK) {
        db_get_int(db, "memory", &memory);
        db_close(db);
    }
    return memory;
}

static Error limit_memory(int64_t limit)
{
    Database *db;
    Error e = db_open(own_path("/settings"), OPEN_WRITE, &db, NULL, 0);

    if (e == OK)
        e = db_set_int(db, "memory_limit", limit);
    return e == OK ? db_close(db) : e;
}

/* more: how much one thread with a small stack takes. */
static int memory_limit(int one)
{
    int64_t before = own_memory();
    int number;

    NEED(before > 0 && limit_memory(before + one - 1) == OK);
    NEED(thread_start("a", set_to_7, &global, SMALL, &number) == ERROR_NO_MEMORY);
    NEED(limit_memory(before + one) == OK);
    NEED(thread_start("a", check_number, &number, SMALL, &number) == OK);
    wait_finished(1);
    while (own_memory() != before) /* it may be used again */
        sleep_ms(1);
    NEED(thread_start("a", check_number, &number, SMALL, &number) == OK && number == 3);
    wait_finished(2);

    /* On memory that the program has already, only what the kernel adds counts. */
    while (own_memory() != before)
        sleep_ms(1);
    NEED(limit_memory(before + one - SMALL - 1) == OK);
    NEED(thread_start_on("a", set_to_7, &global, given, SMALL, &number) == ERROR_NO_MEMORY);
    NEED(limit_memory(before + one - SMALL) == OK);
    NEED(thread_start("a", set_to_7, &global, SMALL, &number) == ERROR_NO_MEMORY);
    NEED(thread_start_on("a", check_number, &number, given, SMALL, &number) == OK && number == 4);
    wait_finished(3);
    while (own_memory() != before)
        sleep_ms(1);
    return atomic_load(&wrong);
}

/* ---- One thing, two threads ---- */

static Stream *stream;
static Block *block;
static atomic_int answer;

static void read_stream(void *data)
{
    char byte;

    atomic_store(&answer, (int)stream_read(stream, data ? data : &byte, 1, NULL, FOREVER));
    atomic_fetch_add(&finished, 1);
}

static void lock_file(void *data)
{
    bool died = true;

    atomic_store((atomic_int *)data, 1);
    NEED_HERE(res_lock(HANDLE(block), FOREVER, &died) == OK && !died);
    atomic_fetch_add(&finished, 1); /* it ends with the lock */
}

static int common(void)
{
    atomic_int begun = 0;
    bool died;

    NEED(stream_open(PIPE, OPEN_READ, &stream, 0) == OK);
    NEED(thread_start("reader", read_stream, NULL, 0, NULL) == OK);
    sleep_ms(20);
    NEED(stream_close(stream) == OK);
    wait_finished(1);
    NEED(atomic_load(&answer) == ERROR_GONE);

    NEED(block_open(path, OPEN_WRITE, &block) == OK && res_lock(HANDLE(block), 0, &died) == OK);
    NEED(thread_start("locker", lock_file, &begun, 0, NULL) == OK);
    while (!atomic_load(&begun))
        sleep_ms(1);
    sleep_ms(20);
    NEED(atomic_load(&finished) == 1);
    NEED(res_unlock(HANDLE(block)) == OK);
    wait_finished(2);
    NEED(res_lock(HANDLE(block), FOREVER, &died) == OK && died);
    return atomic_load(&wrong);
}

/* ---- Memory that goes away during a call ---- */

static atomic_uintptr_t lent;

/* The address stays in the call of the main thread after this one has ended. */
static void lend_stack(void *data)
{
    char byte = 0;

    atomic_store(&lent, (uintptr_t)&byte);
    while (atomic_load(&global) != *(int *)data)
        sleep_ms(1);
}

static void send_later(void *data)
{
    Stream *to;

    atomic_store(&global, *(int *)data); /* the other one may end */
    sleep_ms(50);
    NEED_HERE(stream_open(PIPE, OPEN_WRITE, &to, 0) == OK);
    NEED_HERE(stream_write(to, "b", 1, NULL, FOREVER) == OK && stream_close(to) == OK);
}

static int memory_goes(void)
{
    static int go_on = 3;
    void *memory;
    size_t got = 0;
    char byte;

    NEED(stream_open(PIPE, OPEN_WRITE, &stream, 0) == OK);
    /* In a block that is closed. */
    NEED(block_open(path, OPEN_WRITE, &block) == OK && block_map(block, &memory) == OK);
    NEED(thread_start("reader", read_stream, memory, 0, NULL) == OK);
    sleep_ms(20);
    NEED(block_close(block) == OK);
    sleep_ms(20);
    NEED(atomic_load(&finished) == 0 && stream_write(stream, "a", 1, NULL, FOREVER) == OK);
    wait_finished(1);
    NEED(atomic_load(&answer) == OK);
    /* It closed when the call ended, and was saved. The end of the call may still be on its way. */
    do {
        NEED(block_open(path, OPEN_READ, &block) == OK);
        NEED(block_read(block, 0, &byte, 1, &got) == OK && got == 1 && block_close(block) == OK);
    } while (byte != 'a');

    /* In the stack of a thread that ends. */
    NEED(thread_start("lender", lend_stack, &go_on, SMALL, NULL) == OK);
    while (!atomic_load(&lent))
        sleep_ms(1);
    NEED(thread_start("sender", send_later, &go_on, 0, NULL) == OK);
    NEED(stream_read(stream, (void *)atomic_load(&lent), 1, NULL, FOREVER) == OK);
    return atomic_load(&wrong);
}

/* ---- On a stack that the program gives ---- */

#ifdef __riscv /* the PC gives the thread another one */
#define USES_GIVEN true
#else
#define USES_GIVEN false
#endif

typedef struct {
    char *memory;
    int number;
} GivenStack;

static atomic_bool may_end;

static void check_given(void *data)
{
    const GivenStack *stack = data;
    char local = 0;
    uintptr_t at = (uintptr_t)&local, start = (uintptr_t)stack->memory;

    NEED_HERE(stack->number == thread_number());
    if (USES_GIVEN)
        NEED_HERE(at >= start && at < start + SMALL);
    atomic_fetch_add(&finished, 1);
    while (!atomic_load(&may_end))
        sleep_ms(1);
}

static Error start_given(GivenStack *stack, char *memory)
{
    stack->memory = memory;
    return thread_start_on("given", check_given, stack, memory, SMALL, &stack->number);
}

/* Until it isn't in the program's list any more. */
static void wait_gone(int thread)
{
    char inside[40], digits[12];
    size_t count = 0, size = sizeof "/threads/" - 1;
    Database *db;

    for (int rest = thread; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    memcpy(inside, "/threads/", size);
    while (count)
        inside[size++] = digits[--count];
    memcpy(inside + size, "/info", sizeof "/info");
    while (db_open(own_path(inside), OPEN_READ, &db, NULL, 0) == OK) {
        db_close(db);
        sleep_ms(1);
    }
}

static int given_errors(void)
{
    int number = 5;

    NEED(thread_start_on("a", set_to_7, &global, given, 0, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start_on("a", set_to_7, &global, given, SMALL - 16, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start_on("a", set_to_7, &global, given, SMALL + 8, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start_on("a", set_to_7, &global, given, 1024 * 1024 + 16, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start_on("a", set_to_7, &global, given + 8, SMALL, &number) == ERROR_BAD_REQUEST);
    NEED(thread_start_on("a", NULL, &global, given, SMALL, &number) == ERROR_BAD_REQUEST);
    NEED(number == 5);
    return 0;
}

/* A read of another thread may still write there after the thread is gone. */
static int end_during_read(void)
{
    static int go_on = 4;
    int lender, reader;
    Stream *to;

    atomic_store(&finished, 0);
    NEED(stream_open(PIPE, OPEN_READ, &stream, 0) == OK && stream_open(PIPE, OPEN_WRITE, &to, 0) == OK);
    NEED(thread_start_on("lender", lend_stack, &go_on, given, SMALL, &lender) == OK);
    while (!atomic_load(&lent))
        sleep_ms(1);
    NEED(thread_start("reader", read_stream, (void *)atomic_load(&lent), SMALL, &reader) == OK);
    sleep_ms(20);
    atomic_store(&global, go_on);
    if (USES_GIVEN) /* otherwise it waits for the read, since its stack goes away */
        wait_gone(lender);
    NEED(stream_write(to, "c", 1, NULL, FOREVER) == OK);
    wait_finished(1);
    NEED(atomic_load(&answer) == OK);
    if (USES_GIVEN)
        NEED(*(char *)atomic_load(&lent) == 'c');
    wait_gone(lender);
    wait_gone(reader);
    return stream_close(stream) == OK && stream_close(to) == OK ? 0 : __LINE__;
}

static int on_given(int at_once)
{
    static GivenStack stacks[16];
    void *memory;
    size_t size;
    int line = given_errors();

    if (line)
        return line;
    NEED(memory_more(&memory, &size) == OK && size >= (size_t)at_once * SMALL);
    for (int i = 0; i < at_once; i++)
        NEED(start_given(&stacks[i], (char *)memory + i * SMALL) == OK);
    NEED(start_given(&stacks[at_once], given) == OK); /* a variable */
    wait_finished(at_once + 1);
    atomic_store(&may_end, true);
    for (int i = 0; i <= at_once; i++)
        wait_gone(stacks[i].number);

    /* Once it isn't listed, nothing touches the memory. */
    for (int i = 0; i < 100; i++) {
        NEED(start_given(&stacks[0], given) == OK);
        wait_gone(stacks[0].number);
        memset(given, 0x5a, SMALL);
        sleep_ms(i % 2);
        for (int j = 0; j < SMALL; j++)
            NEED(given[j] == 0x5a);
    }
    line = end_during_read();
    return line ? line : atomic_load(&wrong);
}

/* Each one ends the program. */
static int give_wrong(int which)
{
    static const _Alignas(16) char constant[SMALL] = { 1 };

    switch (which) {
    case 1: thread_start_on("a", set_to_7, &global, (void *)16, SMALL, NULL); break;
    case 2: thread_start_on("a", set_to_7, &global, (void *)constant, SMALL, NULL); break;
    case 3: thread_start_on("a", set_to_7, &global, given, 1024 * 1024, NULL); break; /* only its start */
    }
    return -1;
}

/* ---- The end of the program ---- */

static void calculate(void *data)
{
    for (volatile unsigned i = 0;; i++)
        if (data && i % 1000 == 0) /* ThreadSanitizer can't stop one that never calls */
            thread_number();
}

static void wait_forever(void *data)
{
    (void)data;
    sleep_ms(FOREVER);
}

static void hold_lock(void *data)
{
    Block *b;

    NEED_HERE(block_open(path, OPEN_WRITE, &b) == OK && res_lock(HANDLE(b), FOREVER, NULL) == OK);
    atomic_store((atomic_int *)data, 1);
    sleep_ms(FOREVER);
}

static void write_often(void *data)
{
    Stream *file;

    (void)data;
    NEED_HERE(stream_open("/tmp/written", OPEN_WRITE | OPEN_CREATE, &file, 0) == OK);
    for (;;)
        NEED_HERE(stream_write(file, "0123456789", 10, NULL, FOREVER) == OK &&
                  stream_move(file, 0, FROM_START, NULL) == OK);
}

static void crash(void *data)
{
    (void)data;
    *(volatile int *)BAD = 1;
}

static void bad_call(void *data)
{
    (void)data;
    log_text(BAD, 5);
}

static void exit_with_6(void *data)
{
    (void)data;
    program_exit(6);
}

/* how: the first letter says how it ends; with a second one, a thread calculates without calls. */
static int end_with_others(const char *how)
{
    static atomic_int locked;

    LOG(""); /* before the threads: see log_text */
    NEED(thread_start("calculating", calculate, how[1] ? NULL : &locked, SMALL, NULL) == OK);
    NEED(thread_start("waiting", wait_forever, NULL, SMALL, NULL) == OK);
    NEED(thread_start("holding", hold_lock, &locked, SMALL, NULL) == OK);
    NEED(thread_start("writing", write_often, NULL, SMALL, NULL) == OK);
    while (!atomic_load(&locked))
        sleep_ms(1);
    NEED(atomic_load(&wrong) == 0);
    switch (how[0]) {
    case 'r': return 5;
    case 'e': NEED(thread_start("ending", exit_with_6, NULL, 0, NULL) == OK); break;
    case 'c': NEED(thread_start("decode", crash, NULL, 0, NULL) == OK); break;
    case 'b': NEED(thread_start("decode", bad_call, NULL, 0, NULL) == OK); break;
    case 'f': NEED(thread_start("decode", (void (*)(void *))BAD, NULL, 0, NULL) == OK); break;
    case 'm': crash(NULL); break;
    case '2': NEED(thread_start("decode", crash, NULL, 0, NULL) == OK); crash(NULL); break;
    case 'w': LOG("waiting"); break;
    }
    sleep_ms(FOREVER);
    return -1;
}

/* Main ends at any moment, or one of the others does it. */
static int end_soon(int time)
{
    static const char name[] = "short";
    void (*const functions[4])(void *) = { wait_forever, set_to_7, exit_with_6, check_number };
    static int numbers[4];

    for (int i = 0; i < 4; i++) /* no memory: the board has no area left */
        if (i != 2 || time % 3 == 0)
            thread_start(name, functions[i], &numbers[i], SMALL, &numbers[i]);
    for (volatile int i = 0; i < time * 50; i++)
        ;
    return atomic_load(&wrong);
}

/* ---- For the folder and the pause ---- */

static void wait_for_pipe(void *data)
{
    (void)data;
    read_stream(NULL);
}

/* data: its place in the block, where it counts. */
static void count_forever(void *data)
{
    int place = *(int *)data;

    for (uint32_t i = 1;; i++)
        NEED_HERE(block_write(block, (uint64_t)place * sizeof i, &i, sizeof i, NULL) == OK);
}

static int count_together(int threads)
{
    static int places[16];

    NEED(block_open(path, OPEN_WRITE, &block) == OK);
    for (int i = 0; i < threads; i++) {
        places[i] = i;
        NEED(thread_start("counting", count_forever, &places[i], SMALL, NULL) == OK);
    }
    LOG("waiting");
    sleep_ms(FOREVER);
    return -1;
}

static int be_looked_at(void)
{
    NEED(stream_open(PIPE, OPEN_READ, &stream, 0) == OK);
    NEED(thread_start("reader", wait_for_pipe, NULL, 5000, NULL) == OK);
    NEED(thread_start("calculating", calculate, &finished, 0, NULL) == OK);
    LOG("waiting");
    wait_finished(1);
    LOG("waiting");
    sleep_ms(FOREVER);
    return -1;
}

static int start_forever(void)
{
    LOG("waiting");
    for (;;)
        if (thread_start("short", set_to_7, &global, SMALL, NULL) != OK)
            sleep_ms(1);
    return -1;
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    path = argv[2];
    const char *more = argv[3];
    switch (argv[1][0]) {
    case 's': return start_many(number_in(more), 3);
    case 'e': return errors();
    case 'm': return memory_limit(number_in(more));
    case 'c': return common();
    case 'o': return on_given(number_in(more));
    case 'w': return give_wrong(number_in(more));
    case 'g': return memory_goes();
    case 'x': return end_with_others(more);
    case 'r': return end_soon(number_in(more));
    case 'p': return count_together(number_in(more));
    case 'l': return be_looked_at();
    case 'f': return start_forever();
    }
    return -1;
}
