/* Turns into another program, which is this one again with other arguments, in the way that the letter of the
 * second argument says. Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#include <stdatomic.h>
#include <string.h> /* gcc-calls.c has these functions */

#ifdef __aarch64__ /* or GCC calls functions of its library, which programs don't have */
#pragma GCC target("no-outline-atomics")
#endif

#define BAD ((void *)8)
#define SELF "/tmp/replace.prog"
#define OTHER "/tmp/other name.prog" /* the same file */
#define PIPE "/shared/pipe"
#define SMALL 4096

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static char digits[4][12];

static const char *text_of(int number, int place)
{
    char *at = digits[place] + sizeof digits[place] - 1;

    do
        *--at = (char)('0' + number % 10);
    while ((number /= 10));
    return at;
}

static int number_in(const char *text)
{
    int number = 0;

    while (*text >= '0' && *text <= '9')
        number = number * 10 + *text++ - '0';
    return number;
}

static bool same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* /proc/12, and what is in it. */
static const char *own_path(const char *inside)
{
    static char path[40] = "/proc/";
    const char *number = text_of(process_own()->number, 3);
    size_t size = 6;

    while (*number)
        path[size++] = *number++;
    do
        path[size++] = *inside;
    while (*inside++);
    return path;
}

static Error replace(const char *path, const char *letter, const char *more)
{
    const char *args[] = { "replace", letter, more, NULL };

    return process_replace(&(ProcessDescription){ .path = path, .args = args });
}

/* As many times as the text says, and then returns 7. */
static int again(const char *times)
{
    int left = number_in(times);

    if (left == 0)
        return 7;
    replace(SELF, "a", text_of(left - 1, 0));
    return __LINE__;
}

/* ---- What stays and what goes ---- */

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

static int keep(void)
{
    Stream *streams[3];
    Database *db;
    Block *block;
    void *memory;
    size_t size;
    int child;
    const char *child_args[] = { "replace", "w", NULL };
    int64_t before = own_memory();

    for (int i = 0; i < 3; i++)
        NEED(stream_open(PIPE, OPEN_WRITE, &streams[i], 0) == OK);
    NEED(process_register("replaced/1") == OK);
    NEED(process_start(&(ProcessDescription){ .path = SELF, .args = child_args, .ends_with_parent = true },
                       &child) == OK);
    /* It isn't saved: that is done when the program goes away. */
    NEED(db_open("/tmp/saved.toml", OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK);
    NEED(db_set_int(db, "number", 14) == OK);
    NEED(block_open("/tmp/mapped", OPEN_WRITE, &block) == OK && block_map(block, &memory) == OK);
    *(char *)memory = 'M';
    NEED(memory_more(&memory, &size) == OK && own_memory() > before);

    const char *args[] = { "new", "n", text_of(process_own()->number, 0), text_of((int)(before / 1024), 1), "",
                           "two words", NULL };
    const char *env[] = { "HOME=/home", NULL };
    const InheritedResource gives = { "output", HANDLE(streams[2]) };
    process_replace(&(ProcessDescription){ .path = OTHER, .args = args, .env = env, .folder = "/tmp",
                                           .resources = &gives, .resource_count = 1 });
    return __LINE__;
}

static int kept(int argc, char **argv)
{
    const ProcessStart *own = process_own();
    Stream *s;
    char text[32];
    Database *db;

    NEED(argc == 6 && !argv[4][0] && same(argv[5], "two words"));
    NEED(own->number == number_in(argv[2]) && same(own->folder, "/tmp"));
    NEED(own->env[0] && same(own->env[0], "HOME=/home") && !own->env[1]);
    NEED(thread_number() == 1 && own_memory() / 1024 == number_in(argv[3]));
    /* It has one thing open, and not the three streams, the block and the database. */
    NEED(get_inherited_stream("output", &s) == OK && stream_write(s, "new", 3, NULL, 0) == OK);
    for (long place = 1; place < 8; place++)
        NEED(stream_close((Stream *)(1L << 16 | place)) == ERROR_BAD_REQUEST);
    NEED(get_inherited_stream("input", &s) == ERROR_NOT_FOUND);
    NEED(db_open("/proc/replaced/1/info", OPEN_READ, &db, NULL, 0) == OK);
    NEED(db_get_text(db, "path", text, sizeof text, NULL) == OK && same(text, OTHER));
    NEED(db_get_text(db, "name", text, sizeof text, NULL) == OK && same(text, "other name"));
    LOG("waiting");
    sleep_ms(FOREVER);
    return __LINE__;
}

/* ---- Errors ---- */

static Error replace_with(const char *path, const char **args, const InheritedResource *resource)
{
    return process_replace(&(ProcessDescription){ .path = path, .args = args, .resources = resource,
                                                  .resource_count = resource ? 1 : 0 });
}

static int errors(void)
{
    static char large[17 * 1024];
    const char *args[] = { "replace", "r", "9", NULL }, *many[] = { "replace", large, NULL };
    Stream *s;
    char byte;

    NEED(stream_open(PIPE, OPEN_WRITE, &s, 0) == OK);
    memset(large, 'a', sizeof large - 1);
    NEED(replace_with("/tmp/none", args, NULL) == ERROR_FILE_NOT_FOUND);
    NEED(replace_with("/tmp", args, NULL) == ERROR_NOT_A_PROGRAM);
    NEED(replace_with("/tmp/mapped", args, NULL) == ERROR_NOT_A_PROGRAM);
    NEED(replace_with(NULL, args, NULL) == ERROR_BAD_REQUEST);
    NEED(replace_with(SELF, NULL, NULL) == ERROR_BAD_REQUEST);
    NEED(replace_with(SELF, args + 3, NULL) == ERROR_BAD_REQUEST);
    NEED(replace_with(SELF, many, NULL) == ERROR_PROCESS_TOO_MANY_ARGS);
    NEED(replace_with(SELF, args, &(InheritedResource){ "", HANDLE(s) }) == ERROR_BAD_REQUEST);
    NEED(replace_with(SELF, args, &(InheritedResource){ "a", BAD }) == ERROR_BAD_REQUEST);
    NEED(stream_write(s, "a", 1, NULL, 0) == OK && stream_read(s, &byte, 1, NULL, 0) == OK);
    return 0;
}

/* ---- With other threads ---- */

static atomic_int locked;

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

static void read_forever(void *data)
{
    Stream *s;
    char byte;

    (void)data;
    if (stream_open(PIPE, OPEN_READ, &s, 0) == OK)
        stream_read(s, &byte, 1, NULL, FOREVER);
}

static void hold_lock(void *data)
{
    Block *b;

    (void)data;
    if (block_open("/tmp/mapped", OPEN_WRITE, &b) == OK && res_lock(HANDLE(b), FOREVER, NULL) == OK)
        atomic_store(&locked, 1);
    sleep_ms(FOREVER);
}

static void replace_with_data(void *data)
{
    replace(SELF, "r", data);
}

/* how: "m", the main thread does it; "o", another one; "2", two at once. With a second letter, one
 * calculates without calls. */
static int with_threads(const char *how)
{
    NEED(thread_start("calculating", calculate, how[1] ? NULL : &locked, SMALL, NULL) == OK);
    NEED(thread_start("waiting", wait_forever, NULL, SMALL, NULL) == OK);
    NEED(thread_start("reading", read_forever, NULL, SMALL, NULL) == OK);
    NEED(thread_start("holding", hold_lock, NULL, SMALL, NULL) == OK);
    while (!atomic_load(&locked))
        sleep_ms(1);
    if (how[0] != 'm')
        NEED(thread_start("replacing", replace_with_data, "5", 0, NULL) == OK);
    if (how[0] == 'o')
        calculate(&locked);
    replace_with_data("5");
    return __LINE__;
}

/* ---- Signals and pauses ---- */

/* Opens its signals, and turns into another once something comes in the pipe. */
static int replace_later(const char *letter)
{
    Stream *own, *s;
    char text[64];

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own, 0) == OK);
    NEED(stream_open(PIPE, OPEN_READ, &s, 0) == OK);
    LOG("waiting");
    NEED(stream_read(s, text, sizeof text, NULL, FOREVER) == OK);
    replace(SELF, letter, "0");
    return __LINE__;
}

/* The first message that waits in its signals is the one that came to the last program. */
static int read_old_signal(void)
{
    Stream *own;
    char text[64];
    size_t got;

    NEED(stream_open(own_path("/signals"), OPEN_READ, &own, 0) == OK);
    NEED(stream_read(own, text, sizeof text, &got, 0) == OK && got == 5 && memcmp(text, "hello", 5) == 0);
    return 0;
}

int main(int argc, char **argv)
{
    const char *more = argc > 2 ? argv[2] : "";

    switch (argc > 1 ? argv[1][0] : '\0') {
    case 'a': return again(more);
    case 'r': return number_in(more);
    case 'k': return keep();
    case 'n': return kept(argc, argv);
    case 'e': return errors();
    case 'b': process_replace(BAD); break;
    case 't': return with_threads(more);
    case 'l': return replace_later(more);
    case 'o': return read_old_signal();
    case 'x': replace(OTHER, "c", ""); break;
    case 'c': *(volatile int *)BAD = 1; break;
    case 's': replace("/dev/slow", "r", "9"); return 3;
    case 'w': LOG("waiting"); sleep_ms(FOREVER);
    }
    return __LINE__;
}
