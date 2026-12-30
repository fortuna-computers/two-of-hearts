/* The `shared` of programs and threads, which ends with them. The programs are use-shared.c of test/programs/. */
#include "program-tests.h"

#include "block.h"
#include "part.h"
#include "process/process_internal.h"
#include "stream.h"

#define PROGRAM "/tmp/use-shared.prog"

#ifdef ESP_PLATFORM
#define PROGRAMS 200
#else
#define PROGRAMS 1000
#endif
#define AT_ONCE 4

typedef struct {
    char text[80];
} Path;

/* ---- Help ---- */

static void put_file(void)
{
    Block *block;

    CHECK(block_open(PROGRAM, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    CHECK(block_write(block, 0, program, program_size, NULL) == OK && block_close(block) == OK);
}

static Path path_of(int number, const char *inside)
{
    Path path;

    snprintf(path.text, sizeof path.text, "/proc/%d%s", number, inside);
    return path;
}

static uint64_t ipc_value(const char *name)
{
    ValueData data = { 0 };
    PartValue value;

    CHECK(part_value_find(part_find("ipc"), name, &value) && part_value_read(&value, &data) == OK);
    return data.unsigned_number;
}

static void write_to(const char *path, const char *text)
{
    Stream *s = NULL;

    CHECK(stream_open(path, OPEN_WRITE, &s, 0) == OK);
    if (!s)
        test_end();
    CHECK(stream_write(s, text, strlen(text), NULL, 0) == OK && stream_close(s) == OK);
}

static void check_ended_well(Started *s, const char *letter)
{
    wait_end(s);
    check_worked(letter, &s->end);
}

/* how: "f", it finishes; "c", it crashes; "s", it is stopped. It must be waiting. */
static void end_owner(Started *s, const char *how)
{
    if (*how == 's')
        CHECK(process_end(s->number) == OK);
    else
        write_to("/shared/go", how);
    wait_end(s);
    CHECK(s->end.reason == (*how == 's'   ? PROCESS_STOPPED
                            : *how == 'c' ? PROCESS_CRASHED
                                          : PROCESS_FINISHED));
}

/* ---- The tests ---- */

static void test_server(void)
{
    Started server, client;

    start_waiting(&server, "S", "", "");
    start_program(&client, "C", "", "");
    check_ended_well(&client, "C");
    check_ended_well(&server, "S");
    CHECK(update("/shared", (DbChange[]){ { .action = DB_REMOVE, .key = "requests" }, { 0 } }) == OK);
}

/* What waits for a stream of a program that ends, in each way. */
static void test_gone(void)
{
    static const char *const waits[] = { "r", "w", "a" }, *const ends[] = { "f", "c", "s" };

    for (int i = 0; i < 9; i++) {
        Started owner, waiting;

        start_waiting(&owner, "o", "", "");
        start_waiting(&waiting, "w", path_of(owner.number, "/shared/queue").text, waits[i % 3]);
        end_owner(&owner, ends[i / 3]);
        check_ended_well(&waiting, "w");
    }
    wait_programs(0);
}

/* What ends otherwise, seen from the kernel. */
static void test_owner_ends(void)
{
    Started owner, user, visitor;
    Stream *pipe, *queue, *changes;
    char text[8];
    size_t size;

    start_waiting(&owner, "o", "", "");
    Path folder = path_of(owner.number, "/shared");
    CHECK(strcmp(names_in(folder.text), "queue pipe block data folder ") == 0);
    CHECK(ipc_value("folders") == 2);
    start_waiting(&user, "u", folder.text, "");
    start_waiting(&visitor, "v", folder.text, "");
    CHECK(stream_open(path_of(owner.number, "/shared/pipe").text, OPEN_READ, &pipe, 0) == OK);
    CHECK(stream_open(path_of(owner.number, "/shared/queue").text, OPEN_READ, &queue, 0) == OK);
    Database *open = open_db(folder.text, OPEN_READ);
    CHECK(db_subscribe(open, "", &changes) == OK);

    CHECK(process_end(owner.number) == OK);
    wait_end(&owner);
    check_ended_well(&visitor, "v"); /* it was reading there */
    wait_programs(1);
    CHECK(open_error(folder.text, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(stream_read(changes, text, sizeof text, NULL, SOON_US / 1000) != ERROR_TIME_LIMIT);
    DbType type;
    CHECK(db_get_type(open, "queue", &type) == ERROR_GONE);
    CHECK(stream_read(queue, text, sizeof text, NULL, 0) == ERROR_GONE);
    CHECK(stream_read(pipe, text, sizeof text, &size, 0) == OK && size == 4 && memcmp(text, "last", 4) == 0);
    CHECK(stream_read(pipe, text, sizeof text, NULL, 0) == ERROR_STREAM_END);
    CHECK(stream_close(changes) == OK && stream_close(queue) == OK && stream_close(pipe) == OK);
    db_close(open);
    CHECK(ipc_value("folders") == 1);

    write_to("/shared/go", "g");
    check_ended_well(&user, "u");
    wait_programs(0);
}

/* Its parent hears that it ended after all is gone. */
static void test_order(void)
{
    const char *args[] = { "use-shared", "e", "f", NULL };
    char text[SIGNAL_SIZE] = "";
    Started parent;
    Stream *heard;
    int number = 0;

    start_waiting(&parent, "o", "", "");
    CHECK(stream_open(path_of(parent.number, "/signals").text, OPEN_READ, &heard, 0) == OK);
    CHECK(process_start_from(parent.number, &(ProcessDescription){ .path = PROGRAM, .args = args },
                             &number) == OK);
    CHECK(stream_read(heard, text, sizeof text, NULL, SOON_US / 1000) == OK);
    Error e = open_error(path_of(number, "/shared").text, OPEN_READ);
    CHECK(strncmp(text, "ended ", 6) == 0 && strcmp(strrchr(text, ' '), " 0") == 0);
    CHECK(e == ERROR_GONE || e == ERROR_FILE_NOT_FOUND);
    CHECK(ipc_value("folders") == 2); /* /shared, and that of the parent */
    CHECK(stream_close(heard) == OK);
    end_owner(&parent, "s");
    wait_programs(0);
}

static void test_pipe(void)
{
    check_works("p", "", "");
    wait_programs(0);
    CHECK(logged_times("all came") == 1);
}

static void test_threads(void)
{
    Started owner, other;

    start_waiting(&owner, "m", "", "");
    CHECK(strcmp(names_in(path_of(owner.number, "/threads/1/shared").text), "mutex ") == 0);
    CHECK(open_error(path_of(owner.number, "/threads/9/shared").text, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(path_of(owner.number, "/threads/shared").text, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    start_waiting(&other, "M", path_of(owner.number, "/threads/1/shared/mutex").text, "");
    end_owner(&owner, "c");
    check_ended_well(&other, "M");

    check_works("t", "", "");
    wait_programs(0);
}

static Error move(const char *from, const char *name, const char *to)
{
    Database *source = open_db(from, OPEN_WRITE), *target = open_db(to, OPEN_WRITE);
    Error e = db_move(source, name, target, "moved", false);

    if (e == OK)
        e = db_flush(source);
    if (e != OK)
        db_undo(source);
    CHECK(db_close(source) == OK && db_close(target) == OK);
    return e;
}

static void test_changing(void)
{
    static const DbChange wrong[] = {
        { .action = DB_SET, .key = "shared", .value.type = DB_OBJECT },
        { .action = DB_REMOVE, .key = "shared" },
        { .action = DB_MOVE, .key = "shared", .new_key = "other" },
    };
    Started a, b;

    start_waiting(&a, "o", "", "");
    start_waiting(&b, "o", "", "");
    Path from = path_of(a.number, "/shared"), program_folder = path_of(a.number, "");
    CHECK(move(from.text, "block", path_of(b.number, "/shared").text) == ERROR_NOT_SUPPORTED);
    CHECK(move(from.text, "block", "/shared") == ERROR_NOT_SUPPORTED);
    CHECK(move("/shared", "go", from.text) == ERROR_NOT_SUPPORTED);
    CHECK(move(from.text, "block", path_of(a.number, "/threads/1/shared").text) == ERROR_NOT_SUPPORTED);
    CHECK(move(from.text, "block", program_folder.text) == ERROR_NOT_SUPPORTED);
    CHECK(move(from.text, "block", path_of(a.number, "/shared/folder").text) == OK);
    CHECK(open_error(path_of(a.number, "/shared/folder/moved").text, OPEN_READ) == OK);
    CHECK(open_error(from.text, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(open_error(path_of(a.number, "/sharedx").text, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        CHECK(update(program_folder.text, (DbChange[]){ wrong[i], { 0 } }) == ERROR_FILE_READ_ONLY);
        CHECK(update(path_of(a.number, "/threads/1").text, (DbChange[]){ wrong[i], { 0 } }) ==
              ERROR_NOT_SUPPORTED);
    }
    end_owner(&a, "s");
    end_owner(&b, "s");
    wait_programs(0);
}

static void test_others(void)
{
    Started named, owner, writer;

    start_waiting(&named, "n", "", "");
    write_to("/proc/player/1/shared/commands", "play");
    check_ended_well(&named, "n");

    check_works("R", "", "");

    start_waiting(&owner, "o", "", "");
    start_waiting(&writer, "s", path_of(owner.number, "/signals").text, "");
    CHECK(process_end(owner.number) == OK);
    wait_end(&owner);
    wait_programs(1);
    write_to("/shared/go", "g");
    check_ended_well(&writer, "s");
    wait_programs(0);
}

/* A module keeps its own until process_forget_all, and then begins again. */
static void test_module(void)
{
    int number = 0;
    Stream *s;
    char byte;

    CHECK(process_add_module("module", &number) == OK);
    Path folder = path_of(number, "/shared");
    for (int i = 0; i < 2; i++) {
        Database *db = open_db(folder.text, OPEN_WRITE);
        CHECK(db_set_empty(db, "a", DB_OBJECT) == OK && db_set_text(db, "a/type", "stream") == OK);
        CHECK(db_close(db) == OK);
        CHECK(stream_open(path_of(number, "/shared/a").text, OPEN_READ, &s, 0) == OK);
        process_forget_all(number);
        CHECK(stream_read(s, &byte, 1, NULL, 0) == ERROR_GONE && stream_close(s) == OK);
        CHECK(strcmp(names_in(folder.text), "") == 0);
    }
    process_forget_all(number); /* the last listing made one */
}

static atomic_bool looking;
static atomic_bool looked;

/* All that is in the `shared` of the programs, while they end. */
static void look_all(void *arg)
{
    static const char *const names[] = { "/shared/stream", "/shared/block", "/shared/data", "/shared/none",
                                         "/threads/1/shared/mutex", "/threads/1/shared" };
    unsigned round = 0;

    (void)arg;
    while (atomic_load(&looking)) {
        ProcessInfo list[AT_ONCE + 1];
        size_t count = processes_list(list, AT_ONCE + 1);

        for (size_t i = 0; i < count && i < AT_ONCE + 1; i++) {
            Database *db;
            Keys *keys;
            char name[40], text[40];
            DbValue value = { .text = text, .text_size = sizeof text };

            if (list[i].module) /* its `shared` would stay */
                continue;
            open_error(path_of(list[i].number, names[round++ % 6]).text, OPEN_WRITE);
            if (db_open(path_of(list[i].number, "/shared").text, OPEN_READ, &db, NULL, 0) != OK)
                continue;
            if (db_keys_start(db, "", &keys) == OK) {
                while (db_keys_next(keys, name, sizeof name, &value) == OK)
                    value.text_size = sizeof text;
                db_keys_end(keys);
            }
            db_close(db);
        }
        thread_sleep(1); /* or on the board no program would run: they are below this thread */
    }
    atomic_store(&looked, true);
}

static void test_many(void)
{
    static const char *const ends[] = { "f", "c", "s" };
    static Started started[AT_ONCE];

    atomic_store(&looking, true);
    CHECK(thread_create("looking", look_all, NULL, 32 * KB, PRIORITY_NORMAL));
    for (int i = 0; i < PROGRAMS; i++) {
        Started *s = &started[i % AT_ONCE];
        const char *how = ends[i % 3];

        if (i >= AT_ONCE) {
            if (ends[(i - AT_ONCE) % 3][0] == 's')
                process_end(s->number);
            wait_end(s);
        }
        start_program(s, "e", how, "");
    }
    for (int i = PROGRAMS; i < PROGRAMS + AT_ONCE; i++) {
        Started *s = &started[i % AT_ONCE];

        if (ends[(i - AT_ONCE) % 3][0] == 's')
            process_end(s->number);
        wait_end(s);
    }
    wait_programs(1); /* the module */
    atomic_store(&looking, false);
    WAIT_SOON(atomic_load(&looked));
    CHECK(atomic_load(&looked) && logged_times("failed in line") == 0);
}

void kernel_main(void)
{
    program_tests_init("use-shared");
    process_folder_init();
    processes_start_thread();
    put_file();
    create_shared("go", "stream", "message", NULL, 1);

    test_server();
    size_t before = settled_memory();
    test_gone();
    test_owner_ends();
    test_order();
    test_pipe();
    test_threads();
    test_changing();
    test_others();
    check_memory(before);
    test_module();
    before = settled_memory();
    test_many();
    check_memory(before);
    CHECK(ipc_value("things") == 1); /* go */
    test_end();
}
