/* Copies and moves files, and looks at the copies of other programs, in the way that the letter of the second
 * argument says. The third is a path, and the fourth says more. */
#include "resources.h"

#include <stdatomic.h>
#include <string.h> /* gcc-calls.c has these functions */

#ifdef __aarch64__ /* or GCC calls functions of its library, which programs don't have */
#pragma GCC target("no-outline-atomics")
#endif

#define BAD ((const char *)8)

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return 1000 + __LINE__; \
    } while (0)

static bool same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* ---- Two at once ---- */

typedef struct {
    const char *from, *to;
    atomic_int result; /* an Error, or -1 */
} Copying;

static void copy_there(void *data)
{
    Copying *c = data;

    atomic_store(&c->result, (int)file_copy(c->from, c->to, true));
}

static int wait_result(Copying *c)
{
    while (atomic_load(&c->result) == -1)
        sleep_ms(1);
    return atomic_load(&c->result);
}

/* The second one in the main thread, to another card: on the same one, the first could keep the card for itself. */
static int copy_twice(const char *from, const char *to)
{
    static Copying first = { .result = -1 };

    first.from = from;
    first.to = to;
    NEED(thread_start("first", copy_there, &first, 4096, NULL) == OK);
    Error second = file_copy(from, "/sd2/a", false);
    NEED(wait_result(&first) == OK);
    return (int)second;
}

/* ---- A job ---- */

static Error remove_in(const char *folder, const char *name)
{
    Database *db;
    Error e = db_open(folder, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    e = db_remove(db, name);
    if (e == OK)
        e = res_flush(HANDLE(db), NULL);
    db_undo(db);
    db_close(db);
    return e;
}

/* All its keys, until it ends. action: what it must be. */
static int watch(const char *path, const char *action)
{
    static const char *const names[] = { "action", "from", "to", "done", "total" };
    Database *job;
    Keys *keys;
    char text[64], given[64];
    int64_t before = -1, done = 0, total = 0;
    int rises = 0;
    Error e;

    NEED(db_open(path, OPEN_READ, &job, NULL, 0) == OK);
    NEED(db_keys_start(job, "", &keys) == OK);
    for (int i = 0; i < 5; i++) {
        DbValue value = { .text = given, .text_size = sizeof given };

        NEED(db_keys_next(keys, text, sizeof text, &value) == OK && same(text, names[i]));
    }
    NEED(db_keys_next(keys, text, sizeof text, &(DbValue){ 0 }) == ERROR_KEYS_END);
    db_keys_end(keys);
    NEED(db_get_text(job, "action", text, sizeof text, NULL) == OK && same(text, action));
    NEED(db_get_text(job, "from", text, sizeof text, NULL) == OK && same(text, "/tmp/a"));
    NEED(db_get_text(job, "to", text, sizeof text, NULL) == OK && same(text, "/sd/a"));
    NEED(db_get_int(job, "other", &done) == ERROR_NOT_FOUND);
    while ((e = db_get_int(job, "done", &done)) == OK) {
        NEED(done >= before);
        rises += done > before;
        before = done;
        e = db_get_int(job, "total", &total);
        NEED(e == ERROR_GONE || (e == OK && total >= done));
        sleep_ms(1);
    }
    NEED(e == ERROR_GONE && rises > 3);
    NEED(db_get_text(job, "from", text, sizeof text, NULL) == ERROR_GONE);
    db_close(job);
    return 0;
}

/* ---- At any moment ---- */

/* "/proc/12" or "/proc/12/jobs". */
static const char *path_of(int number, const char *inside)
{
    static char text[40];
    char digits[12];
    size_t count = 0, size = sizeof "/proc/" - 1;

    for (int rest = number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    memcpy(text, "/proc/", size);
    while (count)
        text[size++] = digits[--count];
    do
        text[size++] = *inside;
    while (*inside++);
    return text;
}

/* Copies in one thread, and meanwhile cancels the copy of a program that began near this one, or ends it. */
static int disturb(const char *to, const char *digits)
{
    static Copying copying = { .from = "/tmp/a", .result = -1 };
    unsigned random = 0;
    int number = process_own()->number;

    while (*digits)
        random = random * 10 + (unsigned)(*digits++ - '0');
    copying.to = to;
    NEED(thread_start("copy", copy_there, &copying, 4096, NULL) == OK);
    if (random % 2)
        sleep_ms(random / 2 % 4);
    number += (int)(random / 8 % 7) - 3;
    if (number > 0 && random / 64 % 4)
        remove_in(path_of(number, "/jobs"), "1");
    else if (number > 0)
        remove_in("/proc", path_of(number, "") + sizeof "/proc/" - 1);
    int result = wait_result(&copying);
    NEED(result == OK || result == ERROR_CANCELLED);
    return 0;
}

/* ---- Turning into another program ---- */

typedef struct {
    const char *from, *to;
    int jobs; /* it waits until there are so many */
} Replacing;

static bool has_job(const char *inside)
{
    Database *job;

    if (db_open(path_of(process_own()->number, inside), OPEN_READ, &job, NULL, 0) != OK)
        return false;
    db_close(job);
    return true;
}

static void replace_soon(void *data)
{
    const Replacing *r = data;
    const char *args[] = { "use-files", "q", r->from, r->to, NULL };

    while (!has_job(r->jobs == 1 ? "/jobs/1" : "/jobs/2"))
        sleep_ms(1);
    process_replace(&(ProcessDescription){ .path = "/tmp/use-files.prog", .args = args });
}

/* While a thread copies. main_copies: the main thread does too, and another one replaces the program. */
static int replace_during(const char *from, const char *to, bool main_copies)
{
    static Copying copying = { .result = -1 };
    static Replacing replacing;

    copying.from = from;
    copying.to = to;
    replacing = (Replacing){ from, to, main_copies ? 2 : 1 };
    NEED(thread_start("copy", copy_there, &copying, 4096, NULL) == OK);
    if (main_copies) {
        NEED(thread_start("replace", replace_soon, &replacing, 4096, NULL) == OK);
        file_copy(from, "/sd2/a", false);
    } else {
        replace_soon(&replacing);
    }
    return 1000 + __LINE__;
}

/* What it turns into. ERROR_FILE_EXISTS: the copy of the last program wasn't cancelled. */
static int after_replace(const char *from, const char *to)
{
    NEED(!has_job("/jobs/1") && !has_job("/jobs/2"));
    return (int)file_copy(from, to, false);
}

int main(int count, const char *const *args)
{
    if (count < 4)
        return 1;
    const char *path = args[2], *more = args[3];
    switch (args[1][0]) {
    case 'c': return (int)file_copy(path, more, false);
    case 'C': return (int)file_copy(path, more, true);
    case 'm': return (int)file_move(path, more, false);
    case 'M': return (int)file_move(path, more, true);
    case 'b': return (int)file_copy(BAD, more, false);
    case 'B': return (int)file_move(path, BAD, false);
    case 't': return copy_twice(path, more);
    case 'r': return (int)remove_in(path, more);
    case 'w': return watch(path, more);
    case 'd': return disturb(path, more);
    case 'p': return replace_during(path, more, false);
    case 'P': return replace_during(path, more, true);
    case 'q': return after_replace(path, more);
    default: return 1;
    }
}
