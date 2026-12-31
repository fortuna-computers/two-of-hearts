/* Has a function that runs when its signals get a message, and is interrupted in the way that the letter of the second
 * argument says; the third is a path. Returns 0, or the line of the first thing that wasn't as it should. */
#include "on-signal.h"
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#ifdef __aarch64__ /* or GCC calls functions of its library, which programs don't have */
#pragma GCC target("no-outline-atomics")
#endif

#define SELF "/tmp/on-signal.prog"
#define LONG_MS 100000 /* a limit that isn't over when the message comes */

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static Seen *seen;
static Stream *own; /* its signals */
static void *place[5]; /* for longjmp; there is no C library */
static volatile int running, wrong; /* wrong: the line of what the function found wrong */
static volatile int last_in_order;

/* ---- The function ---- */

static bool is_text(const char *text, size_t size, const char *expected)
{
    while (size > 0 && *expected && *text == *expected)
        size--, text++, expected++;
    return size == 0 && !*expected;
}

/* Of a message that is only a number, or 0. */
static int number_in(const char *text, size_t size)
{
    int number = 0;

    for (; size > 0; size--, text++) {
        if (*text < '0' || *text > '9')
            return 0;
        number = number * 10 + *text - '0';
    }
    return number;
}

static void take(const char *text, size_t size)
{
    int number = number_in(text, size);

    if (number && number != last_in_order + 1)
        wrong = __LINE__;
    if (number)
        last_in_order = number;
    if (is_text(text, size, "stop"))
        atomic_fetch_add(&seen->stops, 1);
    else if (is_text(text, size, "continue") && atomic_load(&seen->stops) == 0)
        wrong = __LINE__; /* the test sent "stop" before it */
    atomic_fetch_add(&seen->messages, 1);
}

static void read_all(void)
{
    char text[64];
    size_t got;
    Error e;

    while ((e = stream_read(own, text, sizeof text, &got, 0)) == OK)
        take(text, got);
    if (e != ERROR_TIME_LIMIT)
        wrong = __LINE__;
}

static void begin(void)
{
    running = running + 1;
    if (running != 1) /* never inside itself */
        wrong = __LINE__;
    atomic_fetch_add(&seen->runs, 1);
}

static void on_signal(void)
{
    begin();
    read_all();
    running = running - 1;
}

static void leave_on_signal(void)
{
    begin();
    read_all();
    __builtin_longjmp(place, 1);
}

/* Makes a copy itself, which a "stop" that comes meanwhile doesn't cancel. */
static void copy_on_signal(void)
{
    begin();
    read_all();
    if (atomic_load(&seen->runs) == 1) {
        atomic_store(&seen->step, 2);
        atomic_store(&seen->result, file_copy("/dev/test/file", "/tmp/copy", false));
    }
    running = running - 1;
}

/* ---- Help ---- */

static Error open_own(void)
{
    char path[40] = "/proc/", digits[12];
    size_t size = 6, count = 0;

    for (int rest = process_own()->number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    while (count)
        path[size++] = digits[--count];
    memcpy(path + size, "/signals", sizeof "/signals");
    return stream_open(path, OPEN_READ, &own, 0);
}

static void show(int step)
{
    atomic_store(&seen->step, step);
}

/* Without calls. */
static void calculate(void)
{
    static volatile unsigned sum;

    for (int i = 0; i < 1000; i++)
        sum = sum * 33 + 7;
}

static void calculate_until(const atomic_int *number, int least)
{
    while (atomic_load(number) < least)
        calculate();
}

/* ---- Calculating ---- */

static int stop_calculation(void)
{
    show(1);
    calculate_until(&seen->stops, 1);
    NEED(atomic_load(&seen->runs) == 1);
    return wrong;
}

static int leave_function(void)
{
    static volatile int left;

    NEED(process_on_signal(NULL) == OK);
    if (__builtin_setjmp(place)) {
        left = left + 1;
        running = 0;
        NEED(atomic_load(&seen->runs) == left);
    }
    if (left == TIMES)
        return wrong;
    NEED(process_on_signal(leave_on_signal) == OK);
    show(left + 1);
    for (;;)
        calculate();
}

static int take_burst(void)
{
    show(1);
    calculate_until(&seen->messages, BURST);
    NEED(last_in_order == BURST && atomic_load(&seen->runs) <= BURST);
    return wrong;
}

/* ---- Calls that wait ---- */

static void hold_lock(void *block)
{
    res_lock(HANDLE((Block *)block), FOREVER, NULL);
    atomic_store(&seen->further, 1);
    sleep_ms(FOREVER);
}

static Error fill(Stream *pipe)
{
    static char full[PIPE_SIZE];

    return stream_write(pipe, full, sizeof full, NULL, 0);
}

/* One call of each kind, which waits. */
static Error wait_in(int kind, Stream *empty, Stream *full, Block *locked, uint32_t limit_ms)
{
    char byte = 0;
    Wait wait = { HANDLE(empty), WAIT_READ, true };
    Stream *stream;
    Database *db;
    Error e;

    switch (kind) {
    case 0: return stream_read(empty, &byte, 1, NULL, limit_ms);
    case 1: return stream_write(full, &byte, 1, NULL, limit_ms);
    case 2:
        e = res_wait(&wait, 1, limit_ms);
        return wait.ready ? ERROR_BAD_REQUEST : e;
    case 3: return res_wait(NULL, 0, limit_ms);
    case 4: return res_lock(HANDLE(locked), limit_ms, NULL);
    case 5:
        e = stream_open("/dev/test/slow", OPEN_READ, &stream, limit_ms);
        return stream ? ERROR_BAD_REQUEST : e;
    default:
        e = db_open("/dev/test/slow-database", OPEN_READ, &db, NULL, limit_ms);
        return db ? ERROR_BAD_REQUEST : e;
    }
}

#define KINDS 7

static Error open_all(Stream **empty, Stream **full, Block **locked)
{
    Stream *writer;
    Error e = stream_open("/shared/empty", OPEN_READ, empty, 0);

    if (e == OK) /* or it would end instead of being empty */
        e = stream_open("/shared/empty", OPEN_WRITE, &writer, 0);
    if (e == OK)
        e = stream_open("/shared/full", OPEN_WRITE, full, 0);
    if (e == OK)
        e = fill(*full);
    if (e == OK)
        e = block_open("/shared/lock", OPEN_READ, locked);
    if (e == OK)
        e = thread_start("holder", hold_lock, *locked, 4096, NULL);
    while (e == OK && !atomic_load(&seen->further))
        sleep_ms(1);
    return e;
}

static int interrupt_waits(void)
{
    Stream *empty, *full;
    Block *locked;

    NEED(open_all(&empty, &full, &locked) == OK);
    for (int i = 0; i < 2 * KINDS; i++) {
        show(i + 1);
        Error e = wait_in(i % KINDS, empty, full, locked, i < KINDS ? FOREVER : LONG_MS);
        atomic_store(&seen->result, e);
        NEED(e == ERROR_INTERRUPTED);
        NEED(atomic_load(&seen->runs) == i + 1 && atomic_load(&seen->messages) == i + 1);
    }
    return wrong;
}

/* While many messages come. */
static int try_without_waiting(void)
{
    Stream *empty, *full;
    Block *locked;

    NEED(open_all(&empty, &full, &locked) == OK);
    show(1);
    for (int i = 0; atomic_load(&seen->stops) == 0; i++)
        NEED(wait_in(i % KINDS, empty, full, locked, 0) == ERROR_TIME_LIMIT);
    return wrong;
}

/* The kernel's test reads as much as the pipe can hold, so that more goes in. */
static int write_part(bool with_count)
{
    static char text[PART_SIZE];
    size_t written = 0;
    Stream *pipe;

    for (size_t i = 0; i < sizeof text; i++)
        text[i] = (char)(i % 251);
    NEED(stream_open("/shared/full", OPEN_WRITE, &pipe, 0) == OK);
    show(1);
    Error e = stream_write(pipe, text, sizeof text, with_count ? &written : NULL, FOREVER);
    NEED(e == (with_count ? OK : ERROR_INTERRUPTED));
    NEED(atomic_load(&seen->runs) == 1);
    atomic_store(&seen->result, (int)written);
    return wrong;
}

/* Another one is writing in the same file, so this one waits for its turn, but not only until the message. */
static int write_file(const char *path)
{
    size_t written;
    Stream *file;

    NEED(stream_open(path, OPEN_WRITE, &file, 0) == OK);
    show(1);
    NEED(stream_write(file, "abc", 3, &written, FOREVER) == OK && written == 3);
    NEED(atomic_load(&seen->runs) == 1);
    return wrong;
}

/* The message is for one of the two: the function, or a read that was just ending. */
static int wait_for_own(void)
{
    char text[64];
    size_t got;

    for (int i = 1; i <= TIMES; i++) {
        show(i);
        Error e = stream_read(own, text, sizeof text, &got, FOREVER);
        if (e == OK)
            take(text, got);
        else
            NEED(e == ERROR_INTERRUPTED);
        calculate_until(&seen->runs, i); /* it may run a little later than the read that took the message */
        NEED(atomic_load(&seen->messages) == i);
    }
    return wrong;
}

static void wait_in_further(void *data)
{
    Stream *pipe;
    char byte;
    int result = 1;

    (void)data;
    if (process_on_signal(on_signal) == ERROR_BAD_REQUEST && process_on_signal(NULL) == ERROR_BAD_REQUEST &&
        stream_open("/shared/empty", OPEN_READ, &pipe, 0) == OK) {
        atomic_store(&seen->further, 1);
        result = stream_read(pipe, &byte, 1, NULL, FOREVER) == OK ? 2 : 3;
    }
    atomic_store(&seen->further, result == 1 ? 4 : result);
}

static int keep_further_waiting(void)
{
    NEED(thread_start("further", wait_in_further, NULL, 4096, NULL) == OK);
    show(1);
    calculate_until(&seen->further, 2);
    NEED(atomic_load(&seen->further) == 2);
    NEED(atomic_load(&seen->runs) >= 1);
    return wrong;
}

/* ---- Giving the function ---- */

/* The test sends "a" before the first step, "b" after the second. */
static int give_function(void)
{
    char text[64];
    size_t got;

    NEED(process_on_signal(on_signal) == ERROR_BAD_REQUEST && process_on_signal(NULL) == OK);
    show(1);
    calculate_until(&seen->go, 1);
    NEED(open_own() == OK);
    calculate();
    NEED(atomic_load(&seen->runs) == 0);
    NEED(process_on_signal(on_signal) == OK);
    NEED(atomic_load(&seen->runs) == 1 && atomic_load(&seen->messages) == 1);
    NEED(process_on_signal(on_signal) == OK && atomic_load(&seen->runs) == 1); /* nothing waits there now */

    NEED(process_on_signal(NULL) == OK);
    show(2);
    calculate_until(&seen->go, 2);
    NEED(res_wait(NULL, 0, 20) == ERROR_TIME_LIMIT);
    NEED(atomic_load(&seen->runs) == 1);
    NEED(stream_read(own, text, sizeof text, &got, 0) == OK && is_text(text, got, "b"));
    return wrong;
}

/* ---- Copies ---- */

static int copy_file(const char *path, bool move)
{
    show(1);
    Error e = (move ? file_move : file_copy)(path, "/tmp/copy", false);
    atomic_store(&seen->result, e);
    /* A message that came just before the call has interrupted before it. */
    calculate_until(&seen->runs, 1);
    return wrong;
}

static int copy_in_function(void)
{
    show(1);
    calculate_until(&seen->stops, 2);
    NEED(atomic_load(&seen->result) == OK && atomic_load(&seen->runs) == 2);
    return wrong;
}

static void copy_there(void *data)
{
    (void)data;
    atomic_store(&seen->result, file_copy("/dev/test/file", "/tmp/copy", false));
    atomic_store(&seen->further, 1);
}

static int copy_in_further(void)
{
    atomic_store(&seen->result, -1);
    NEED(thread_start("copy", copy_there, NULL, 4096, NULL) == OK);
    show(1);
    calculate_until(&seen->further, 1);
    return wrong;
}

/* ---- The end ---- */

static int replace_itself(void)
{
    const char *args[] = { "on-signal", "z", NULL };

    NEED(process_replace(&(ProcessDescription){ .path = SELF, .args = args }) == OK);
    return __LINE__;
}

/* The next program: it has no function and hasn't opened its signals. */
static int be_replaced(void)
{
    show(2);
    while (res_wait(NULL, 0, 1) == ERROR_TIME_LIMIT)
        calculate();
    return __LINE__;
}

/* It calculates, waits, and is interrupted in both. */
static int go_on_forever(void)
{
    show(1);
    for (;;) {
        for (int i = 0; i < 20; i++)
            calculate();
        Error e = res_wait(NULL, 0, 1);
        NEED(e == ERROR_TIME_LIMIT || e == ERROR_INTERRUPTED);
        if (wrong)
            return wrong;
    }
}

int main(int argc, char **argv)
{
    Block *block;
    void *memory;

    NEED(argc >= 2);
    char how = argv[1][0];
    NEED(block_open("/shared/seen", OPEN_WRITE, &block) == OK && block_map(block, &memory) == OK);
    seen = memory;
    if (how == 'g')
        return give_function();
    if (how == 'z')
        return be_replaced();
    NEED(open_own() == OK);
    if (how == 'n') { /* this kernel can't */
        show(1);
        return process_on_signal(on_signal) == ERROR_NOT_SUPPORTED ? 0 : __LINE__;
    }
    NEED(process_on_signal(how == 'i' ? copy_on_signal : on_signal) == OK);
    switch (how) {
    case 'c': return stop_calculation();
    case 'l': return leave_function();
    case 'b': return take_burst();
    case 'w': return interrupt_waits();
    case 't': return try_without_waiting();
    case 'p': return write_part(true);
    case 'P': return write_part(false);
    case 'F': return write_file(argv[2]);
    case 'o': return wait_for_own();
    case 'f': return keep_further_waiting();
    case 'k': return copy_file(argv[2], false);
    case 'm': return copy_file(argv[2], true);
    case 'i': return copy_in_function();
    case 'K': return copy_in_further();
    case 'r': return replace_itself();
    case 'e': return go_on_forever();
    }
    return __LINE__;
}
