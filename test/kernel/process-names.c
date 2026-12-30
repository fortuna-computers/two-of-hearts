/* The names that programs register: links to their folders in /proc. */
#include "process-tests.h"

#include "process/names.h"
#include "process/process_internal.h"

#define ROUNDS 1000
#define MOST_NAMES 16

/* ---- Programs ---- */

static void *file, *wrong_file;
static size_t file_size, wrong_size;

typedef struct {
    atomic_bool ended;
    ProcessEnd end;
    int number;
    const char *watched; /* a path that must be free by then */
} Started;

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    Started *s = arg;

    (void)number;
    s->end = *end;
    if (s->watched)
        CHECK(open_error(s->watched, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    atomic_store(&s->ended, true);
}

/* names: up to MOST_NAMES + 1, and NULL after the last. */
static void start(Started *s, const char *program, const char *const *names)
{
    const char *args[MOST_NAMES + 3] = { program };

    for (int i = 0; names[i]; i++)
        args[i + 1] = names[i];
    *s = (Started){ .watched = s->watched };
    CHECK(process_start_file(program, file, file_size, &(ProcessArguments){ .args = args }, on_end, s,
                             &s->number) == CODE_OK);
}

/* What the call answers for the last of these names. */
static int answer_for(const char *const *names)
{
    Started s = { 0 };

    start(&s, "register", names);
    WAIT_SOON(atomic_load(&s.ended));
    CHECK(atomic_load(&s.ended) && s.end.reason == PROCESS_FINISHED);
    return s.end.result;
}

#define ANSWER(...) answer_for((const char *const[]){ __VA_ARGS__, NULL })

/* Returns when the last name is there. */
static void start_staying(Started *s, const char *const *names)
{
    char path[80];
    int last = 0;

    start(s, "stay", names);
    while (names[last + 1])
        last++;
    snprintf(path, sizeof path, "/proc/%s", names[last]);
    WAIT_SOON(open_error(path, OPEN_READ) == OK || atomic_load(&s->ended));
    CHECK(!atomic_load(&s->ended));
}

#define STAY(s, ...) start_staying(s, (const char *const[]){ __VA_ARGS__, NULL })

static void end_program(Started *s)
{
    process_end(s->number);
    WAIT_SOON(atomic_load(&s->ended));
    CHECK(atomic_load(&s->ended));
}

/* ---- The rules ---- */

static void test_bad_names(void)
{
    static const char longest[] = "a23456789/123456789/123456789/123456789/123456789/123456789/123";
    static const char too_long[] = "a23456789/123456789/123456789/123456789/123456789/123456789/1234";
    static const char *const bad[] = {
        "", "/", "/a", "a/", "a//b", ".", "..", "a/..", "a/./b", "12", "0", "12/a", "\xff", too_long,
    };

    CHECK(sizeof longest == 64);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(ANSWER(bad[i]) == ERROR_FILE_BAD_NAME);
    CHECK(ANSWER(longest) == OK);
    CHECK(ANSWER("12a", "a/12", "Name", "name", "maçã/ü", "a b~c") == OK);
    wait_programs(0);
    CHECK(strcmp(names_in("/proc"), "") == 0);
}

static void test_taken(void)
{
    static const char *const free_names[] = { "player/2", "players", "play", "player-1", "Player/1" };
    Started s = { 0 };

    STAY(&s, "player/1");
    CHECK(ANSWER("player/1") == ERROR_FILE_EXISTS);
    CHECK(ANSWER("player") == ERROR_FILE_EXISTS);
    CHECK(ANSWER("player/1/x") == ERROR_FILE_EXISTS);
    for (size_t i = 0; i < sizeof free_names / sizeof free_names[0]; i++)
        CHECK(ANSWER(free_names[i]) == OK);
    CHECK(ANSWER("own", "own") == ERROR_FILE_EXISTS);
    end_program(&s);
    CHECK(ANSWER("player") == OK);
    wait_programs(0);
}

static void test_most(void)
{
    static char texts[MOST_NAMES + 1][8];
    const char *names[MOST_NAMES + 2] = { 0 };

    for (int i = 0; i <= MOST_NAMES; i++) {
        snprintf(texts[i], sizeof texts[i], "n%d", i);
        names[i] = texts[i];
    }
    CHECK(answer_for(names) == ERROR_NO_MEMORY);
    names[MOST_NAMES] = NULL;
    CHECK(answer_for(names) == OK);
    wait_programs(0);
}

/* An address that isn't the program's. */
static void test_bad_address(void)
{
    Started s = { 0 };

    CHECK(process_start_file("wrong", wrong_file, wrong_size, NULL, on_end, &s, &s.number) ==
          CODE_OK);
    WAIT_SOON(atomic_load(&s.ended));
    CHECK(atomic_load(&s.ended) && s.end.reason == PROCESS_CRASHED);
    wait_programs(0);
}

/* ---- In /proc ---- */

static void test_listed(void)
{
    char expected[96], target[24];
    Started a = { 0 }, b = { 0 };

    STAY(&a, "wm", "b/2/x", "b-c", "~x");
    STAY(&b, "b/1", "b/2/y");
    snprintf(expected, sizeof expected, "%d %d b b-c wm ~x ", a.number, b.number);
    CHECK(strcmp(names_in("/proc"), expected) == 0);
    CHECK(strcmp(names_in("/proc/b"), "1 2 ") == 0);
    CHECK(strcmp(names_in("/proc/b/2"), "x y ") == 0);
    CHECK(strcmp(names_in("/proc/b/1"), "info jobs settings shared signals threads ") == 0); /* the program's folder */
    CHECK(open_error("/proc/b/3", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/proc/b/1/x", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/proc/b", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(open_error("/proc/wm", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(open_error("/proc/new", OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_NOT_FOUND);

    Database *db = open_db("/proc", OPEN_READ);
    snprintf(target, sizeof target, "/proc/%d", a.number);
    CHECK(text_is(db, "wm/type", "link") && text_is(db, "wm/to", target));
    CHECK(text_is(db, "~0x/to", target));
    CHECK(text_is(db, "b/type", "folder"));
    CHECK(type_error(db, "b/to") == ERROR_NOT_FOUND);
    CHECK(type_error(db, "b/1") == ERROR_NOT_FOUND);
    CHECK(type_error(db, "c") == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);
    db = open_db("/proc/b", OPEN_READ);
    snprintf(target, sizeof target, "/proc/%d", b.number);
    CHECK(text_is(db, "1/type", "link") && text_is(db, "1/to", target));
    CHECK(text_is(db, "2/type", "folder"));
    CHECK(type_error(db, "3") == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);
    CHECK(strcmp(names_in("/proc/b"), "1 2 ") == 0);

    end_program(&b);
    CHECK(strcmp(names_in("/proc/b"), "2 ") == 0);
    end_program(&a);
    wait_programs(0);
    CHECK(open_error("/proc/b", OPEN_READ) == ERROR_FILE_NOT_FOUND);
}

/* The path without a link gives the program's own folder; the module only says that there is one. */
static void test_link(void)
{
    char found[64], expected[64];
    OpenResource *open;
    Resource *resource;
    Details details;
    Started s = { 0 };

    STAY(&s, "player/1");
    CHECK(resolver_open("/proc/player/1/info", OPEN_READ, &open) == OK);
    CHECK(resolver_begin(open, &resource) == OK);
    CHECK(resource->type == RESOURCE_DATABASE);
    resolver_end(open);
    resolver_close(open);

    Database *db = open_db("/proc/player/1", OPEN_WRITE);
    CHECK(db_info(db, &details) == OK && details.type == RESOURCE_FOLDER);
    CHECK(db_close(db) == OK);
    snprintf(expected, sizeof expected, "/proc/%d/info", s.number);
    snprintf(found, sizeof found, "/proc/player/../%d/info", s.number);
    CHECK(open_error(expected, OPEN_READ) == OK && open_error(found, OPEN_READ) == OK);
    end_program(&s);
    wait_programs(0);
}

static void test_refused(void)
{
    const DbChange remove_folder[] = { { .action = DB_REMOVE, .key = "b" }, { 0 } };
    const DbChange remove_link[] = { { .action = DB_REMOVE, .key = "wm" }, { 0 } };
    const DbChange remove_one[] = { { .action = DB_REMOVE, .key = "1" }, { 0 } };
    const DbChange remove_other[] = { { .action = DB_REMOVE, .key = "2" }, { 0 } };
    const DbChange add[] = { { .action = DB_SET, .key = "2", .value.type = DB_OBJECT }, { 0 } };
    char number[12];
    Started s = { 0 };

    STAY(&s, "wm", "b/1");
    CHECK(update("/proc", remove_folder) == ERROR_FILE_READ_ONLY);
    CHECK(update("/proc", remove_link) == ERROR_FILE_READ_ONLY);
    CHECK(update("/proc/b", remove_one) == ERROR_FILE_READ_ONLY);
    CHECK(update("/proc/b", remove_other) == ERROR_FILE_NOT_FOUND);
    CHECK(update("/proc/b", add) == ERROR_NOT_SUPPORTED);
    snprintf(number, sizeof number, "%d", s.number);
    CHECK(update("/proc", (DbChange[]){ { .action = DB_REMOVE, .key = number }, remove_link[0],
                                        { 0 } }) == ERROR_FILE_READ_ONLY);
    CHECK(!atomic_load(&s.ended));

    /* Through the calls, and by its number. */
    Database *db = open_db("/proc", OPEN_WRITE);
    CHECK(db_remove(db, "wm") == OK && db_flush(db) == ERROR_FILE_READ_ONLY);
    db_undo(db);
    CHECK(db_remove(db, number) == OK && db_close(db) == OK);
    WAIT_SOON(atomic_load(&s.ended));
    CHECK(atomic_load(&s.ended));
    wait_programs(0);
}

/* ---- Its end ---- */

static void test_open_while_ending(void)
{
    size_t before = settled_memory();
    Started s = { .watched = "/proc/b/1" };
    OpenResource *open;
    Resource *resource;

    STAY(&s, "b/1", "b/c/2");
    Database *folder = open_db("/proc/b", OPEN_READ), *inside = open_db("/proc/b/c", OPEN_READ);
    CHECK(resolver_open("/proc/b", OPEN_READ, &open) == OK);
    end_program(&s);
    CHECK(type_error(folder, "1") == ERROR_GONE && type_error(inside, "2") == ERROR_GONE);
    CHECK(resolver_begin(open, &resource) == OK);
    CHECK(resource->update(resource, (DbChange[]){ { .action = DB_REMOVE, .key = "1" }, { 0 } }) ==
          ERROR_GONE);
    resolver_end(open);
    resolver_close(open);

    /* Another program brings the folder back. */
    s.watched = NULL;
    STAY(&s, "b/3");
    CHECK(text_is(folder, "3/type", "link") && type_error(folder, "1") == ERROR_NOT_FOUND);
    CHECK(type_error(inside, "2") == ERROR_GONE);
    CHECK(db_close(folder) == OK && db_close(inside) == OK);
    end_program(&s);
    wait_programs(0);
    check_memory(before);
}

/* ---- Many at once ---- */

static atomic_bool stop_listing;
static atomic_bool listing;

/* Its program may end between two names, and nothing is ever listed twice. */
static void list_always(void *arg)
{
    char name[REGISTERED_SIZE], last[REGISTERED_SIZE];

    (void)arg;
    while (!atomic_load(&stop_listing)) {
        Database *db = open_db("/proc", OPEN_READ);
        Keys *keys;
        DbValue value = { 0 };

        last[0] = '\0';
        CHECK(db_keys_start(db, "", &keys) == OK);
        while (db_keys_next(keys, name, sizeof name, &value) == OK) {
            CHECK(strcmp(name, last) != 0);
            strcpy(last, name);
        }
        db_keys_end(keys);
        CHECK(db_close(db) == OK);
        Error e = open_error("/proc/race/1/info", OPEN_READ);
        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
        thread_sleep(1);
    }
    atomic_store(&listing, false);
}

/* Two programs want the same name: one gets it, and it is free when the end of that one is told. */
static void test_race(void)
{
    static const char *const names[] = { "race/1", "race/2", NULL };
    size_t before = settled_memory();

    atomic_store(&listing, true);
    CHECK(thread_create("list", list_always, NULL, 16 * KB, PRIORITY_PROGRAM_NORMAL));
    for (int i = 0; i < ROUNDS; i++) {
        Started s[2] = { 0 };

        start(&s[0], "stay", names);
        start(&s[1], "stay", names);
        WAIT_SOON(atomic_load(&s[0].ended) || atomic_load(&s[1].ended));
        int loser = atomic_load(&s[1].ended);
        CHECK(atomic_load(&s[loser].ended) && !atomic_load(&s[!loser].ended));
        CHECK(s[loser].end.reason == PROCESS_FINISHED && s[loser].end.result == ERROR_FILE_EXISTS);
        s[!loser].watched = "/proc/race/1"; /* its end wasn't asked for yet */
        end_program(&s[!loser]);
        wait_programs(0);
    }
    atomic_store(&stop_listing, true);
    WAIT_SOON(!atomic_load(&listing));
    CHECK(!atomic_load(&listing));
    check_memory(before);
}

void kernel_main(void)
{
    processes_init();
    file = program_file("register", &file_size); /* on the board this registers the resolver and /rom */
    wrong_file = program_file("register-wrong", &wrong_size);
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    process_folder_init();

    test_bad_names();
    test_taken();
    test_most();
    test_bad_address();
    test_listed();
    test_link();
    test_refused();
    test_open_while_ending();
    test_race();
    test_end();
}
