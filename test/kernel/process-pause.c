/* /proc/12/pause: creating it pauses the program, and removing it continues. The programs are pause.c of
 * test/programs/. */
#include "program-tests.h"

#include "block.h"
#include "process/process_internal.h"
#include "stream.h"

#define PROGRAM "/tmp/pause.prog"
#define ROUNDS 1000
/* Of each of the three threads that pause. Few enough that all the messages fit in the parent's signals,
 * however late it reads them. */
#define PAUSES_EACH 40

/* ---- Help ---- */

/* Each program has a file of its own, where it shows a number. */
static int start(int parent, const char *how, const char *shown)
{
    const char *args[] = { "pause", how, shown, NULL };
    int number = 0, zero = 0;
    Stream *stream;

    CHECK(stream_open(shown, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0) == OK);
    CHECK(stream_write(stream, &zero, sizeof zero, NULL, 0) == OK && stream_close(stream) == OK);
    Error e = process_start_from(parent, &(ProcessDescription){ .path = PROGRAM, .args = args }, &number);
    CHECK(e == OK);
    if (e != OK)
        test_end();
    return number;
}

static int number_in(const char *shown)
{
    int number = -1;
    Block *block;

    CHECK(block_open(shown, OPEN_READ, &block) == OK);
    CHECK(block_read(block, 0, &number, sizeof number, NULL) == OK && block_close(block) == OK);
    return number;
}

static void wait_number(const char *shown, int number)
{
    WAIT_SOON(number_in(shown) >= number);
    CHECK(number_in(shown) >= number);
}

static void check_goes_on(const char *shown)
{
    wait_number(shown, number_in(shown) + 5);
}

/* A call in progress when the pause came may still end, on a busy PC some time later. */
static void check_still(const char *shown)
{
    int before;

    WAIT_SOON((before = number_in(shown), thread_sleep(50), number_in(shown) == before));
    before = number_in(shown);
    thread_sleep(50);
    CHECK(number_in(shown) == before);
}

/* Only for the thread of the test. */
static const char *path_of(int number, const char *inside)
{
    static char path[40];

    snprintf(path, sizeof path, "/proc/%d%s", number, inside);
    return path;
}

static Error open_folder(int number, Database **db)
{
    char path[24];

    snprintf(path, sizeof path, "/proc/%d", number);
    return db_open(path, OPEN_WRITE, db, NULL, 0);
}

static Error create_pause(int number)
{
    Database *db;
    Error e = open_folder(number, &db);

    if (e != OK)
        return e;
    e = db_set_empty(db, "pause", DB_OBJECT);
    if (e == OK)
        e = db_flush(db);
    db_undo(db);
    CHECK(db_close(db) == OK);
    return e;
}

static Error remove_pause(int number)
{
    Database *db;
    Error e = open_folder(number, &db);

    if (e != OK)
        return e;
    e = db_remove(db, "pause");
    if (e == OK)
        e = db_flush(db);
    db_undo(db);
    CHECK(db_close(db) == OK);
    return e;
}

static bool state_is(int number, const char *state)
{
    Database *db = open_db(path_of(number, "/info"), OPEN_READ);
    bool same = text_is(db, "state", state);

    CHECK(db_close(db) == OK);
    return same;
}

static bool is_running(int number)
{
    Process *process = process_use(number);

    if (process)
        process_leave(process);
    return process;
}

static void wait_gone(int number)
{
    WAIT_SOON(!is_running(number));
    CHECK(!is_running(number));
}

static void end(int number)
{
    CHECK(process_end(number) == OK);
    wait_gone(number);
}

static Stream *open_signals(int number)
{
    Stream *stream;
    Error e = stream_open(path_of(number, "/signals"), OPEN_READ, &stream, 0);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return stream;
}

/* The next message, or "" if none comes. */
static const char *next_message(Stream *stream, uint32_t limit_ms)
{
    static char text[SIGNAL_SIZE + 1];
    size_t got;

    if (stream_read(stream, text, SIGNAL_SIZE, &got, limit_ms) != OK)
        return "";
    text[got] = '\0';
    return text;
}

static bool comes(Stream *stream, const char *format, int number)
{
    char expected[SIGNAL_SIZE];

    snprintf(expected, sizeof expected, format, number);
    return strcmp(next_message(stream, SOON_US / 1000), expected) == 0;
}

/* ---- What is in the folder ---- */

static void test_folder(void)
{
    int number = start(0, "c", "/tmp/a");
    const DbChange create = { .action = DB_SET, .key = "pause", .value.type = DB_OBJECT };
    const DbChange wrong[] = {
        { .action = DB_SET, .key = "pause/type", .value = { .type = DB_TEXT, .text = "folder" } },
        { .action = DB_SET, .key = "pause", .value = { .type = DB_INT, .integer = 1 } },
        { .action = DB_SET, .key = "other", .value.type = DB_OBJECT },
        { .action = DB_REMOVE, .key = "other" },
        { .action = DB_MOVE, .key = "pause", .new_key = "other" },
    };
    static const char *const fixed[] = { "info", "settings", "signals" };

    CHECK(strcmp(names_in(path_of(number, "")), "info jobs settings shared signals threads ") == 0);
    CHECK(open_error(path_of(number, "/pause"), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(remove_pause(number) == ERROR_NOT_FOUND);
    CHECK(update(path_of(number, ""), (DbChange[]){ { .action = DB_REMOVE, .key = "pause" }, { 0 } }) ==
          ERROR_NOT_FOUND);
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(update(path_of(number, ""), (DbChange[]){ create, wrong[i], { 0 } }) == ERROR_NOT_SUPPORTED);
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
        DbChange change = { .action = DB_REMOVE, .key = fixed[i] };

        CHECK(update(path_of(number, ""), (DbChange[]){ create, change, { 0 } }) == ERROR_FILE_READ_ONLY);
        change = (DbChange){ .action = DB_SET, .key = fixed[i], .value.type = DB_OBJECT };
        CHECK(update(path_of(number, ""), (DbChange[]){ change, { 0 } }) == ERROR_FILE_READ_ONLY);
    }
    CHECK(state_is(number, "running")); /* all or nothing */

    CHECK(create_pause(number) == OK);
    CHECK(state_is(number, "paused"));
    CHECK(create_pause(number) == ERROR_FILE_EXISTS);
    CHECK(update(path_of(number, ""), (DbChange[]){ create, { 0 } }) == ERROR_FILE_EXISTS);
    CHECK(strcmp(names_in(path_of(number, "")), "info jobs pause settings shared signals threads ") == 0);
    CHECK(strcmp(names_in(path_of(number, "/pause")), "") == 0);
    CHECK(open_error(path_of(number, "/pause"), OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);

    Database *db = open_db(path_of(number, "/pause"), OPEN_READ);
    CHECK(type_is(db, "", DB_OBJECT) && type_error(db, "x") == ERROR_NOT_FOUND);
    CHECK(db_set_text(db, "x", "y") == ERROR_FILE_READ_ONLY);
    CHECK(remove_pause(number) == OK);
    CHECK(type_error(db, "") == ERROR_GONE);
    CHECK(db_close(db) == OK);
    CHECK(open_error(path_of(number, "/pause"), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(remove_pause(number) == ERROR_NOT_FOUND);
    CHECK(state_is(number, "running"));
    end(number);
    CHECK(create_pause(number) == ERROR_FILE_NOT_FOUND);
}

/* ---- Pausing ---- */

static void test_twice(void)
{
    int number = start(0, "c", "/tmp/a");

    for (int i = 0; i < 2; i++) {
        check_goes_on("/tmp/a");
        CHECK(create_pause(number) == OK);
        check_still("/tmp/a");
        CHECK(remove_pause(number) == OK);
    }
    check_goes_on("/tmp/a");
    end(number);
}

/* The pause of kshell and that of the user, one around the other, in all orders. */
static void test_with_kshell(void)
{
    int number = start(0, "c", "/tmp/a"), other = start(0, "c", "/tmp/b");

    for (int order = 0; order < 4; order++) {
        bool user_first = order & 1, user_ends_first = order & 2;

        check_goes_on("/tmp/a");
        if (user_first)
            CHECK(create_pause(number) == OK);
        processes_pause();
        if (!user_first)
            CHECK(create_pause(number) == OK);
        check_still("/tmp/a");
        check_still("/tmp/b");
        if (user_ends_first)
            CHECK(remove_pause(number) == OK);
        else
            processes_resume();
        CHECK(state_is(number, "paused"));
        check_still("/tmp/a");
        if (!user_ends_first)
            check_goes_on("/tmp/b");
        if (user_ends_first)
            processes_resume();
        else
            CHECK(remove_pause(number) == OK);
        CHECK(state_is(number, "running"));
        check_goes_on("/tmp/b");
    }
    check_goes_on("/tmp/a");
    end(number);
    end(other);
}

static void test_itself(void)
{
    int parent = start(0, "c", "/tmp/b");
    Stream *heard = open_signals(parent);
    int number = start(parent, "p", "/tmp/a");

    for (int round = 0; round < 3; round++) {
        CHECK(comes(heard, "paused %d", number));
        CHECK(state_is(number, "paused"));
        thread_sleep(50);
        CHECK(number_in("/tmp/a") == round); /* nothing after the pause has run */
        CHECK(remove_pause(number) == OK);
        CHECK(comes(heard, "continued %d", number));
    }
    CHECK(comes(heard, "ended %d 0", number));
    CHECK(number_in("/tmp/a") == 3);
    CHECK(stream_close(heard) == OK);
    end(parent);
}

/* The time goes on, and so does a read: the program has its message when it continues. */
static void test_in_wait(void)
{
    int parent = start(0, "c", "/tmp/b");
    Stream *heard = open_signals(parent);
    int number = start(parent, "w", "/tmp/a");

    wait_number("/tmp/a", 1);
    CHECK(create_pause(number) == OK && comes(heard, "paused %d", number));
    thread_sleep(400);
    CHECK(number_in("/tmp/a") == 1 && is_running(number));
    CHECK(remove_pause(number) == OK && comes(heard, "continued %d", number));
    CHECK(comes(heard, "ended %d 0", number));

    number = start(parent, "r", "/tmp/a");
    wait_number("/tmp/a", 1);
    CHECK(create_pause(number) == OK && comes(heard, "paused %d", number));
    CHECK(process_tell(number, "stop") == OK);
    thread_sleep(100);
    CHECK(number_in("/tmp/a") == 1 && state_is(number, "paused"));
    CHECK(remove_pause(number) == OK && comes(heard, "continued %d", number));
    CHECK(comes(heard, "ended %d 0", number));
    CHECK(number_in("/tmp/a") == 2);
    CHECK(stream_close(heard) == OK);
    end(parent);
}

static void test_ended(void)
{
    int parent = start(0, "c", "/tmp/b");
    Stream *heard = open_signals(parent);

    for (int with_stop = 0; with_stop < 2; with_stop++) {
        int number = start(parent, "c", "/tmp/a");

        check_goes_on("/tmp/a");
        CHECK(create_pause(number) == OK && comes(heard, "paused %d", number));
        CHECK(with_stop ? process_tell(number, "stop") == OK : process_end(number) == OK);
        CHECK(comes(heard, "ended %d stopped", number));
        wait_gone(number);
    }
    CHECK(stream_close(heard) == OK);
    end(parent);
}

/* ---- Who hears of it ---- */

static void test_messages(void)
{
    int parent = start(0, "c", "/tmp/b");
    Stream *heard = open_signals(parent);
    int silent = start(parent, "c", "/tmp/a"), reads = start(parent, "o", "/tmp/c");

    check_goes_on("/tmp/a");
    check_goes_on("/tmp/c"); /* it has opened its signals */
    Stream *own = open_signals(reads), *not_opened = open_signals(silent);
    CHECK(create_pause(reads) == OK && comes(heard, "paused %d", reads));
    CHECK(strcmp(next_message(own, 0), "") == 0);
    CHECK(remove_pause(reads) == OK && comes(heard, "continued %d", reads));
    CHECK(strcmp(next_message(own, 0), "continue") == 0);
    CHECK(create_pause(silent) == OK && remove_pause(silent) == OK);
    CHECK(comes(heard, "paused %d", silent) && comes(heard, "continued %d", silent));
    CHECK(strcmp(next_message(not_opened, 0), "") == 0);

    processes_pause();
    processes_resume();
    CHECK(strcmp(next_message(own, 0), "") == 0 && strcmp(next_message(heard, 50), "") == 0);
    CHECK(stream_close(own) == OK && stream_close(not_opened) == OK);

    /* The children of a paused program go on, and what they tell it waits. */
    CHECK(create_pause(parent) == OK);
    check_still("/tmp/b");
    check_goes_on("/tmp/a");
    end(silent);
    CHECK(comes(heard, "ended %d stopped", silent));
    CHECK(remove_pause(parent) == OK);
    check_goes_on("/tmp/b");
    CHECK(stream_close(heard) == OK);
    end(reads);
    end(parent);
}

/* ---- Many times ---- */

/* Nothing comes after "ended", and the program always ends. */
static void test_against_its_end(void)
{
    int parent = start(0, "c", "/tmp/b"), paused = 0;
    Stream *heard = open_signals(parent);
    unsigned time = 1;

    for (int i = 0; i < ROUNDS; i++) {
        char ended[SIGNAL_SIZE];
        const char *message;
        int number = start(parent, "e", "/tmp/a");

        time = time * 1103515245 + 12345;
        for (uint64_t until = time_now_us() + (time >> 16) % 300; time_now_us() < until;)
            ;
        Error e = create_pause(number);
        CHECK(e == OK || e == ERROR_GONE || e == ERROR_FILE_NOT_FOUND);
        if (e == OK) {
            paused++;
            e = remove_pause(number); /* it may have been at its last call */
            CHECK(e == OK || e == ERROR_GONE || e == ERROR_NOT_FOUND || e == ERROR_FILE_NOT_FOUND);
        }
        wait_gone(number);
        snprintf(ended, sizeof ended, "ended %d 0", number);
        do
            message = next_message(heard, 0);
        while (strncmp(message, "paused ", 7) == 0 || strncmp(message, "continued ", 10) == 0);
        CHECK(strcmp(message, ended) == 0);
        CHECK(strcmp(next_message(heard, 0), "") == 0);
    }
    log_info("test", "%d of %d were paused", paused, ROUNDS);
    CHECK(stream_close(heard) == OK);
    end(parent);
}

static int target;
static atomic_int threads_left;

static void pause_often(void *arg)
{
    (void)arg;
    for (int i = 0; i < PAUSES_EACH; i++) {
        Error e = i % 2 ? remove_pause(target) : create_pause(target);

        CHECK(e == OK || e == ERROR_FILE_EXISTS || e == ERROR_NOT_FOUND);
    }
    atomic_fetch_sub(&threads_left, 1);
}

/* The parent hears it in the order in which it happened. */
static void test_threads(void)
{
    int parent = start(0, "c", "/tmp/b"), messages = 0;
    Stream *heard = open_signals(parent);

    target = start(parent, "c", "/tmp/a");
    atomic_store(&threads_left, 3);
    for (int i = 0; i < 3; i++)
        CHECK(thread_create("pausing", pause_often, NULL, 16 * KB, PRIORITY_NORMAL));
    for (;;) {
        bool over = atomic_load(&threads_left) == 0;
        const char *message = next_message(heard, 0);

        if (*message)
            CHECK(strncmp(message, messages++ % 2 ? "continued " : "paused ", 7) == 0);
        else if (over)
            break;
        else
            thread_sleep(1);
    }
    CHECK(messages > 0);
    CHECK(state_is(target, messages % 2 ? "paused" : "running"));
    CHECK(stream_close(heard) == OK);
    end(target);
    end(parent);
}

/* ---- The computer stops ---- */

/* One that the user had paused can still save. */
static void test_computer_stops(void)
{
    int number = start(0, "r", "/tmp/a");

    wait_number("/tmp/a", 1);
    CHECK(create_pause(number) == OK);
    processes_pause();
    processes_end();
    CHECK(processes_list(NULL, 0) == 0);
    CHECK(number_in("/tmp/a") == 2);
}

void kernel_main(void)
{
    Block *block;

    program_tests_init("pause");
    processes_start_thread();
    CHECK(block_open(PROGRAM, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    CHECK(block_write(block, 0, program, program_size, NULL) == OK && block_close(block) == OK);

    end(start(0, "c", "/tmp/a")); /* the files stay, and take memory */
    end(start(0, "c", "/tmp/b"));
    end(start(0, "c", "/tmp/c"));
    size_t before = settled_memory();
    test_folder();
    test_twice();
    test_with_kshell();
    test_itself();
    test_in_wait();
    test_ended();
    test_messages();
    test_against_its_end();
    test_threads();
    wait_programs(0);
    check_memory(before);
    test_computer_stops();
    test_end();
}
