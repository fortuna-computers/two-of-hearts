/* For the tests that start one program with letters and paths, many times. */
#ifndef PROGRAM_TESTS_H
#define PROGRAM_TESTS_H

#include "process-tests.h"

#include "block.h"
#include "log.h"
#include "module.h"
#include "platform_limits.h"
#include "resolver.h"

typedef struct {
    int number;
    ProcessEnd end;
    atomic_bool ended;
} Started;

static const char *program_name;
static void *program;
static size_t program_size;
static char *log_text;

/* First of all, and with /tmp and /shared. */
static inline void program_tests_init(const char *name)
{
    log_text = mem_alloc(LOG_SIZE + 1);
    CHECK(log_text != NULL);
    resolver_init();
    modules_init();
    program_name = name;
    program = program_file(name, &program_size);
}

static inline void on_end(int number, const ProcessEnd *end, void *arg)
{
    Started *s = arg;

    (void)number;
    s->end = *end;
    atomic_store(&s->ended, true);
}

static inline void start_program(Started *s, const char *letter, const char *path, const char *more)
{
    const char *args[] = { program_name, letter, path, more, NULL };

    *s = (Started){ 0 };
    CodeStatus status = process_start_file(program_name, program, program_size,
                                           &(ProcessArguments){ .args = args }, on_end, s, &s->number);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
}

static inline void wait_end(Started *s)
{
    WAIT_SOON(atomic_load(&s->ended));
    CHECK(atomic_load(&s->ended));
}

static inline ProcessEnd run_program(const char *letter, const char *path, const char *more)
{
    Started s;
    size_t others = processes_list(NULL, 0);

    start_program(&s, letter, path, more);
    wait_end(&s);
    wait_programs(others);
    return s.end;
}

static inline void check_worked(const char *letter, const ProcessEnd *end)
{
    CHECK(end->reason == PROCESS_FINISHED && end->result == 0);
    if (end->result != 0)
        log_error("test", "%s %s: line %d", program_name, letter, end->result);
}

static inline void check_works(const char *letter, const char *path, const char *more)
{
    ProcessEnd end = run_program(letter, path, more);

    check_worked(letter, &end);
}

static inline int logged_times(const char *text)
{
    int times = 0;

    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (const char *at = log_text; (at = strstr(at, text)); at++)
        times++;
    return times;
}

/* Until it has written "waiting" in the log. */
static inline void start_waiting(Started *s, const char *letter, const char *path, const char *more)
{
    int before = logged_times(": waiting\n");

    start_program(s, letter, path, more);
    WAIT_SOON(logged_times(": waiting\n") > before || atomic_load(&s->ended));
    CHECK(!atomic_load(&s->ended));
    if (atomic_load(&s->ended))
        log_error("test", "%s %s ended: %d", program_name, letter, s->end.result);
}

/* The last line of the log about a crash has this. */
static inline void check_crashed(const ProcessEnd *end, const char *what)
{
    const char *last = "";

    CHECK(end->reason == PROCESS_CRASHED);
    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (const char *at = log_text; (at = strstr(at, " crashed: ")); at++)
        last = at;
    CHECK(strstr(last, what));
}

static inline void put_text(const char *path, const char *text)
{
    Stream *stream;

    CHECK(stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0) == OK);
    CHECK(stream_write(stream, text, strlen(text), NULL, 0) == OK && stream_close(stream) == OK);
}

static inline void put(const char *path, const void *content, size_t size)
{
    Block *block;

    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK && block);
    if (!block)
        test_end();
    CHECK(block_write(block, 0, content, size, NULL) == OK && block_close(block) == OK);
}

/* In a program or library that needs the library `from`: another name, not longer, in its place. */
static inline void rename_need(char *file, size_t size, const char *from, const char *to)
{
    const size_t length = strlen(from) + 1;
    int found = 0;

    CHECK(strlen(to) < length);
    for (size_t at = 0; at + length <= size; at++)
        if (memcmp(file + at, from, length) == 0) {
            memset(file + at, 0, length);
            memcpy(file + at, to, strlen(to));
            found++;
        }
    CHECK(found > 0);
}

/* name: in /shared. what: the key that says more, with its value. */
static inline void create_shared(const char *name, const char *type, const char *what, const char *text,
                                 int64_t number)
{
    char type_key[32], what_key[32];
    Database *shared = open_db("/shared", OPEN_WRITE);

    snprintf(type_key, sizeof type_key, "%s/type", name);
    snprintf(what_key, sizeof what_key, "%s/%s", name, what);
    CHECK(db_set_empty(shared, name, DB_OBJECT) == OK && db_set_text(shared, type_key, type) == OK);
    CHECK((text ? db_set_text(shared, what_key, text) : db_set_int(shared, what_key, number)) == OK);
    CHECK(db_close(shared) == OK);
}

#endif
