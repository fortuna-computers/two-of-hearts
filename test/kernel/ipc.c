/* /shared, and folders of the same kind that end, with a module of the test that gives one. What doesn't
 * depend on the platform is in ipc-folders.c. */
#include "ipc-things.h"
#include "log.h"
#include "platform_limits.h"
#include "resolver/waits.h"

#define KB 1024
#define MB (1024 * KB)
#define STACK 8192

/* ---- /dev/test: a module as `process`, whose folder ends ---- */

static Lock owner_lock; /* covers `owned` */
static CreatedFolder *owned;

static Error open_owned(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    lock(&owner_lock);
    Error e = owned ? created_folder_open(owned, inside, how, resource) : ERROR_FILE_NOT_FOUND;
    unlock(&owner_lock);
    return e;
}

static void begin_owner(void)
{
    CreatedFolder *new = created_folder_new();

    CHECK(new);
    lock(&owner_lock);
    owned = new;
    unlock(&owner_lock);
}

static void end_owner(void)
{
    lock(&owner_lock);
    CreatedFolder *old = owned;
    owned = NULL;
    unlock(&owner_lock);
    created_folder_end(old);
}

/* ---- Waiting ---- */

/* A call that waits, in a thread of its own. The resolver asks whether it was stopped before each sleep,
 * which tells that it is about to wait. */
static atomic_int sleeps;

static bool count_sleep(void)
{
    atomic_fetch_add(&sleeps, 1);
    return false;
}

typedef enum { CALL_READ, CALL_WRITE, CALL_WAIT } CallKind;

typedef struct {
    Stream *stream;
    CallKind kind;
    Error error;
    bool ready;
    atomic_bool over;
} Call;

static void run_call(void *arg)
{
    Call *c = arg;
    char byte = 'x';
    StreamWait wait = { .stream = c->stream, .wanted = WAIT_READ };

    c->error = c->kind == CALL_READ    ? stream_read(c->stream, &byte, 1, NULL, FOREVER)
               : c->kind == CALL_WRITE ? stream_write(c->stream, &byte, 1, NULL, FOREVER)
                                       : stream_wait(&wait, 1, FOREVER);
    c->ready = wait.ready;
    atomic_store(&c->over, true);
}

static void start_waiting(Call *c)
{
    int before = atomic_load(&sleeps);

    atomic_store(&c->over, false);
    CHECK(thread_create("call", run_call, c, STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&sleeps) > before);
    CHECK(atomic_load(&sleeps) > before && !atomic_load(&c->over));
}

static Error finish_call(Call *c)
{
    WAIT_SOON(atomic_load(&c->over));
    CHECK(atomic_load(&c->over));
    if (!atomic_load(&c->over))
        test_end();
    return c->error;
}

static atomic_int threads_ended;

static void wait_threads(int count)
{
    WAIT_SOON(atomic_load(&threads_ended) == count);
    CHECK(atomic_load(&threads_ended) == count);
    if (atomic_load(&threads_ended) != count)
        test_end();
    atomic_store(&threads_ended, 0);
}

/* ---- Creating ---- */

static void test_types(Database *shared)
{
    CHECK(create(shared, "a", "type=stream") == OK);
    CHECK(create(shared, "a", "type=stream") == ERROR_FILE_EXISTS);
    CHECK(create(shared, "a", "type=block") == ERROR_FILE_EXISTS);
    CHECK(create(shared, "b", "type=block") == OK);
    CHECK(create(shared, "d", "type=database") == OK);
    CHECK(create(shared, "f", "type=folder") == OK);
    CHECK(create(shared, "l", "type=link to=/tmp") == OK);
    CHECK(read_value("things") == 5 && read_value("folders") == 1);
    CHECK(look("/shared/a") == OK && look("/shared/b") == OK && look("/shared/d") == OK &&
          look("/shared/f") == OK && look("/shared/l") == OK);
    CHECK(look("/shared/A") == ERROR_FILE_NOT_FOUND);
    CHECK(look("/shared/a/x") == ERROR_FILE_NOT_FOLDER);
    for (const char *name = "abdfl"; *name; name++)
        CHECK(remove_name(shared, (char[]){ *name, '\0' }) == OK);
    CHECK(read_value("things") == 0);

    CHECK(db_set_empty(shared, "x", DB_OBJECT) == OK && db_flush(shared) == ERROR_BAD_REQUEST);
    db_undo(shared);
    CHECK(create(shared, "x", "queue=100") == ERROR_BAD_REQUEST);
    CHECK(create(shared, "x", "type=file") == ERROR_NOT_SUPPORTED);
    CHECK(create(shared, "x", "type=mutex") == ERROR_NOT_SUPPORTED);
    CHECK(create(shared, "x", "type=1") == ERROR_BAD_REQUEST);
    CHECK(create(shared, "..", "type=stream") == ERROR_FILE_BAD_NAME);

    /* Opening creates files, which belong in /tmp. */
    Stream *stream;
    CHECK(stream_open("/shared/x", OPEN_WRITE | OPEN_CREATE, &stream, 0) == ERROR_NOT_SUPPORTED);
    CHECK(stream_open("/shared/x", OPEN_WRITE | OPEN_NEW, &stream, 0) == ERROR_NOT_SUPPORTED);
    CHECK(stream_open("/shared/x", OPEN_WRITE, &stream, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(create(shared, "x", "type=stream") == OK);
    CHECK(stream_open("/shared/x", OPEN_WRITE | OPEN_NEW, &stream, 0) == ERROR_FILE_EXISTS);
    CHECK(stream_open("/shared/x", OPEN_WRITE | OPEN_CREATE, &stream, 0) == OK);
    CHECK(stream_close(stream) == OK && remove_name(shared, "x") == OK);
}

/* ---- Using what was created ---- */

static void test_streams(Database *shared)
{
    Call read = { .kind = CALL_READ };

    CHECK(create(shared, "s", "type=stream message=20") == OK);
    Stream *reader = open_stream("/shared/s", OPEN_READ);
    Stream *writer = open_stream("/shared/s", OPEN_WRITE);
    char sender[SENDER_SIZE], got[20];
    size_t size;
    CHECK(stream_write_as(writer, "12", "hello", 5, NULL, 0) == OK);
    CHECK(stream_read_from(reader, got, sizeof got, &size, sender, sizeof sender, 0) == OK);
    CHECK(size == 5 && memcmp(got, "hello", 5) == 0 && strcmp(sender, "12") == 0);
    read.stream = reader;
    start_waiting(&read);
    CHECK(write_text(writer, "x") == OK && finish_call(&read) == OK);
    CHECK(stream_close(writer) == OK && stream_close(reader) == OK);

    /* What is written waits, also while nobody has it open. */
    writer = open_stream("/shared/s", OPEN_WRITE);
    CHECK(write_text(writer, "kept") == OK && stream_close(writer) == OK);
    reader = open_stream("/shared/s", OPEN_READ);
    CHECK(reads(reader, "kept") && stream_close(reader) == OK);

    CHECK(create(shared, "p", "type=stream pipe=true") == OK);
    reader = open_stream("/shared/p", OPEN_READ);
    writer = open_stream("/shared/p", OPEN_WRITE);
    CHECK(write_text(writer, "last") == OK && stream_close(writer) == OK);
    CHECK(reads(reader, "last") && read_error(reader) == ERROR_STREAM_END);
    CHECK(stream_close(reader) == OK);

    CHECK(create(shared, "e", "type=stream readers=everyone") == OK);
    Stream *other = open_stream("/shared/e", OPEN_READ);
    reader = open_stream("/shared/e", OPEN_READ);
    writer = open_stream("/shared/e", OPEN_WRITE);
    CHECK(write_text(writer, "all") == OK && reads(reader, "all") && reads(other, "all"));
    CHECK(stream_close(writer) == OK && stream_close(reader) == OK && stream_close(other) == OK);
    for (const char *n = "spe"; *n; n++)
        CHECK(remove_name(shared, (char[]){ *n, '\0' }) == OK);
}

static void test_blocks(Database *shared)
{
    void *memory, *same;

    CHECK(create(shared, "b", "type=block size=1000") == OK);
    Block *one = open_block("/shared/b"), *two = open_block("/shared/b");
    CHECK(block_map(one, &memory) == OK && block_map(two, &same) == OK && memory == same);
    CHECK(((char *)memory)[999] == 0);
    strcpy(memory, "seen by both");
    CHECK(block_close(one) == OK && strcmp(same, "seen by both") == 0);
    CHECK(block_close(two) == OK && remove_name(shared, "b") == OK);

    /* A mutex is an empty block: who opens it gets the same resource, which has the lock. */
    OpenResource *first, *second;
    CHECK(create(shared, "mutex", "type=block size=0") == OK);
    CHECK(resolver_open("/shared/mutex", OPEN_READ, &first) == OK &&
          resolver_open("/shared/mutex", OPEN_READ, &second) == OK && first == second);
    resolver_close(first);
    resolver_close(second);
    CHECK(remove_name(shared, "mutex") == OK);
}

static void test_databases(Database *shared)
{
    char text[40];

    CHECK(create(shared, "d", "type=database") == OK);
    Database *one = open_db("/shared/d"), *two = open_db("/shared/d");
    CHECK(lists(keys_of(one, ""), ""));
    CHECK(db_set_int(one, "count", 5) == OK && db_set_empty(one, "names", DB_LIST) == OK);
    CHECK(db_set_text(one, "names/0", "Ana") == OK && db_set_comment(one, "count", "how many") == OK);
    CHECK(type_error(two, "count") == ERROR_NOT_FOUND); /* before the flush */
    CHECK(db_flush(one) == OK && int_is(two, "count", 5) && text_is(two, "names/0", "Ana"));
    CHECK(db_get_comment(two, "count", text, sizeof text, NULL) == OK &&
          strcmp(text, "how many") == 0);

    Stream *changes;
    CHECK(db_subscribe(one, "count", &changes) == OK);
    CHECK(db_set_int(two, "count", 6) == OK && db_flush(two) == OK && int_is(one, "count", 6));
    CHECK(reads(changes, "") && stream_close(changes) == OK);

    Error e = db_set_null(one, "nothing");
    CHECK(e == ERROR_NOT_SUPPORTED || (e == OK && db_flush(one) == ERROR_NOT_SUPPORTED));
    db_undo(one);
    CHECK(db_close(two) == OK && db_close(one) == OK);

    /* It stays while nobody has it open, and is text for who opens it so. */
    Stream *stream = open_stream("/shared/d", OPEN_READ);
    CHECK(reads(stream, "# how many\ncount = 6\nnames = [\"Ana\"]\n") && stream_close(stream) == OK);
    CHECK(remove_name(shared, "d") == OK);
}

/* 1 MB as text, and one byte more. */
static void test_large_database(Database *shared)
{
    const size_t most = MB - strlen("a = \"\"\n");
    char *text = mem_alloc(most + 2);

    CHECK(text);
    memset(text, 'x', most + 1);
    text[most + 1] = '\0';
    CHECK(create(shared, "d", "type=database") == OK);
    Database *db = open_db("/shared/d");
    CHECK(db_set_text(db, "a", text) == OK && db_flush(db) == ERROR_FILE_TOO_BIG);
    db_undo(db);
    CHECK(type_error(db, "a") == ERROR_NOT_FOUND);
    text[most] = '\0';
    CHECK(db_set_text(db, "a", text) == OK && db_flush(db) == OK && type_error(db, "a") == OK);
    CHECK(db_close(db) == OK && remove_name(shared, "d") == OK);
    mem_free(text);
}

/* ---- Removing ---- */

/* Who has it open goes on, and the name is free for another. */
static void test_removing(Database *shared)
{
    char got[4];

    CHECK(create(shared, "s", "type=stream") == OK);
    CHECK(create(shared, "b", "type=block size=4") == OK);
    CHECK(create(shared, "d", "type=database") == OK);
    Stream *stream = open_stream("/shared/s", OPEN_WRITE);
    Block *block = open_block("/shared/b");
    Database *db = open_db("/shared/d");
    CHECK(remove_name(shared, "s") == OK && remove_name(shared, "b") == OK &&
          remove_name(shared, "d") == OK && read_value("things") == 0);
    CHECK(create(shared, "s", "type=database") == OK);

    CHECK(write_text(stream, "on") == OK && reads(stream, "on") && stream_close(stream) == OK);
    CHECK(block_write(block, 0, "abcd", 4, NULL) == OK &&
          block_read(block, 0, got, 4, NULL) == OK && memcmp(got, "abcd", 4) == 0);
    CHECK(block_close(block) == OK);
    CHECK(db_set_int(db, "x", 1) == OK && db_flush(db) == OK && int_is(db, "x", 1));
    CHECK(db_close(db) == OK && remove_name(shared, "s") == OK);
}

/* ---- The end of an owner ---- */

static void test_end_of_owner(Database *shared)
{
    static const char *const small = "type=stream queue=1";
    static Call read = { .kind = CALL_READ }, write = { .kind = CALL_WRITE },
                wait = { .kind = CALL_WAIT };
    char byte;

    begin_owner();
    CHECK(read_value("folders") == 2);
    Database *own = open_db("/dev/test");
    CHECK(create(own, "read", small) == OK && create(own, "write", small) == OK &&
          create(own, "wait", small) == OK && create(own, "unread", small) == OK);
    CHECK(create(own, "pipe", "type=stream pipe=true") == OK);
    CHECK(create(own, "block", "type=block size=4") == OK);
    CHECK(create(own, "db", "type=database") == OK);
    CHECK(create(own, "folder", "type=folder") == OK);
    CHECK(create(own, "link", "type=link to=/shared") == OK);
    Database *folder = open_db("/dev/test/folder");
    CHECK(create(folder, "inside", small) == OK);

    /* What has another owner isn't for moving. */
    CHECK(move_name(own, "block", shared, "x", false) == ERROR_NOT_SUPPORTED);

    read.stream = open_stream("/dev/test/read", OPEN_READ);
    write.stream = open_stream("/dev/test/write", OPEN_WRITE);
    wait.stream = open_stream("/dev/test/wait", OPEN_READ);
    Stream *unread = open_stream("/dev/test/unread", OPEN_WRITE);
    Stream *inside = open_stream("/dev/test/folder/inside", OPEN_READ);
    Stream *pipe = open_stream("/dev/test/pipe", OPEN_WRITE);
    Stream *end = open_stream("/dev/test/pipe", OPEN_READ);
    Block *block = open_block("/dev/test/block");
    Database *db = open_db("/dev/test/db");
    Stream *changes;
    CHECK(db_subscribe(folder, "", &changes) == OK);
    CHECK(write_text(write.stream, "x") == OK && write_text(unread, "x") == OK);
    start_waiting(&read);
    start_waiting(&write);
    start_waiting(&wait);

    end_owner();
    CHECK(finish_call(&read) == ERROR_GONE && finish_call(&write) == ERROR_GONE);
    CHECK(finish_call(&wait) == OK && wait.ready && read_error(wait.stream) == ERROR_GONE);
    CHECK(read_error(unread) == ERROR_GONE && write_text(unread, "y") == ERROR_GONE &&
          read_error(inside) == ERROR_GONE);
    CHECK(look("/dev/test") == ERROR_FILE_NOT_FOUND);
    CHECK(read_value("things") == 0 && read_value("folders") == 1);

    /* The pipe goes on until its last writer; block and database until their last user. */
    CHECK(write_text(pipe, "rest") == OK && stream_close(pipe) == OK);
    CHECK(reads(end, "rest") && read_error(end) == ERROR_STREAM_END && stream_close(end) == OK);
    CHECK(block_write(block, 3, "z", 1, NULL) == OK && block_read(block, 3, &byte, 1, NULL) == OK &&
          byte == 'z' && block_close(block) == OK);
    CHECK(db_set_int(db, "x", 1) == OK && db_flush(db) == OK && int_is(db, "x", 1));

    Keys *keys;
    CHECK(reads(changes, "") && stream_close(changes) == OK);
    CHECK(db_keys_start(own, "", &keys) == ERROR_GONE && type_error(folder, "x") == ERROR_GONE);
    CHECK(db_set_empty(own, "x", DB_OBJECT) == ERROR_GONE || db_flush(own) == ERROR_GONE);
    db_undo(own);
    Details details;
    CHECK(db_info(own, &details) == OK && details.type == RESOURCE_FOLDER && details.id == 0);

    /* The last one that is closed frees the folder: leaks are looked for at the end. */
    CHECK(db_close(own) == OK && db_close(folder) == OK && db_close(db) == OK);
    CHECK(stream_close(read.stream) == OK && stream_close(write.stream) == OK &&
          stream_close(wait.stream) == OK && stream_close(unread) == OK &&
          stream_close(inside) == OK);

    begin_owner(); /* one that nobody used */
    end_owner();
}

/* Between two owners of one Place, as two programs in /proc. */
static CreatedFolder *pair[2];

static Error open_pair(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    if (inside[0] != '0' && inside[0] != '1')
        return ERROR_FILE_NOT_FOUND;
    return created_folder_open(pair[inside[0] - '0'], inside + 1 + (inside[1] == '/'), how, resource);
}

static void test_two_owners(void)
{
    pair[0] = created_folder_new();
    pair[1] = created_folder_new();
    Place *place = resolver_add("pair", open_pair, NULL);
    CHECK(pair[0] && pair[1] && place);
    Database *one = open_db("/dev/pair/0"), *two = open_db("/dev/pair/1");
    CHECK(create(one, "s", "type=stream") == OK);
    CHECK(move_name(one, "s", two, "s", false) == ERROR_NOT_SUPPORTED);
    CHECK(look("/dev/pair/0/s") == OK && look("/dev/pair/1/s") == ERROR_FILE_NOT_FOUND);
    created_folder_end(pair[1]);
    CHECK(move_name(one, "s", one, "s2", false) == OK);
    CHECK(db_close(two) == OK && db_close(one) == OK);
    created_folder_end(pair[0]);
    resolver_remove(place);
}

/* ---- Memory ---- */

/* Takes until little more than MEMORY_KEPT_FREE is left. */
static void test_no_memory(Database *shared)
{
    enum { MOST = 64 };
    static const char *const types[] = { "type=stream", "type=block", "type=database",
                                         "type=folder", "type=link to=y" };
    char options[40];
    void **taken = mem_alloc(MOST * sizeof *taken);
    size_t each = (mem_free_size() - MEMORY_KEPT_FREE) / MOST;
    int count = 0;

    while (count < MOST && (taken[count] = mem_alloc(each)))
        count++;
    CHECK(count == MOST);
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++)
        CHECK(create(shared, "x", types[i]) == ERROR_NO_MEMORY);
    CHECK(read_value("things") == 0 && look("/shared/x") == ERROR_FILE_NOT_FOUND);
    while (count > 0)
        mem_free(taken[--count]);

    /* The name fits, and what is in it doesn't. */
    size_t large = mem_free_size() - MEMORY_KEPT_FREE;
    snprintf(options, sizeof options, "type=block size=%zu", large);
    CHECK(create(shared, "x", options) == ERROR_NO_MEMORY);
    CHECK(read_value("things") == 0 && look("/shared/x") == ERROR_FILE_NOT_FOUND);
    mem_free(taken);
}

/* ---- Speed ---- */

/* For the log: how long the flush of one change takes in a database of about this size, as text. */
static void measure(Database *shared, size_t size)
{
    enum { TIMES = 5 };
    char key[16];
    uint64_t start;

    CHECK(create(shared, "d", "type=database") == OK);
    Database *db = open_db("/shared/d");
    for (size_t i = 0; i < size / 40; i++) { /* each line has about 40 bytes */
        snprintf(key, sizeof key, "name%05u", (unsigned)i);
        CHECK(db_set_text(db, key, "a text of some twenty bytes") == OK);
        if (i % 100 == 99) /* many changes in one flush are slow to gather */
            CHECK(db_flush(db) == OK);
    }
    CHECK(db_flush(db) == OK);
    start = time_now_us();
    for (int i = 0; i < TIMES; i++)
        CHECK(db_set_int(db, "count", i) == OK && db_flush(db) == OK);
    log_info("test", "a flush of one change, in %u bytes: %u us", (unsigned)size,
             (unsigned)((time_now_us() - start) / TIMES));
    CHECK(db_close(db) == OK && remove_name(shared, "d") == OK);
}

/* ---- Several threads ---- */

#define WORKERS 4
#define NAMES 10
#define ROUNDS 2500 /* of each worker */

static bool is_race(Error e)
{
    return e == OK || e == ERROR_FILE_NOT_FOUND || e == ERROR_FILE_EXISTS || e == ERROR_NOT_FOUND ||
           e == ERROR_GONE || e == ERROR_FILE_NOT_EMPTY || e == ERROR_FILE_NOT_FOLDER ||
           e == ERROR_FILE_IS_FOLDER || e == ERROR_BAD_REQUEST;
}

static void use_name(const char *folder, const char *name, int round)
{
    char path[40];
    Stream *stream;
    Block *block;

    snprintf(path, sizeof path, "%s/%s", folder, name);
    Error e = stream_open(path, OPEN_WRITE, &stream, 0);
    if (e == OK) {
        write_text(stream, "x");
        read_error(stream);
        stream_close(stream);
    }
    if (round % 4 == 0 && block_open(path, OPEN_WRITE, &block) == OK) {
        block_write(block, 0, "x", 1, NULL);
        block_close(block);
    }
}

static void work(void *arg)
{
    static const char *const types[] = { "type=stream", "type=block", "type=database",
                                         "type=folder" };
    unsigned random = (unsigned)(intptr_t)arg * 7919 + 1;

    for (int i = 0; i < ROUNDS; i++) {
        const char *folder = random >> 8 & 1 ? "/shared" : "/dev/test";
        char name[4], other[4];
        Database *db;

        random = random * 1103515245 + 12345;
        snprintf(name, sizeof name, "n%u", (random >> 16) % NAMES);
        snprintf(other, sizeof other, "n%u", (random >> 20) % NAMES);
        if (i % 4 == 0) {
            use_name(folder, name, i / 4);
            continue;
        }
        Error e = db_open(folder, OPEN_WRITE, &db, NULL, 0);
        if (e != OK) {
            CHECK(e == ERROR_FILE_NOT_FOUND);
            continue;
        }
        if (i % 4 == 1) {
            e = set_new(db, name, types[(random >> 24) % 4]);
        } else if (i % 4 == 2) {
            e = db_move(db, name, db, other, true);
        } else {
            e = db_remove(db, name);
        }
        CHECK(is_race(e));
        e = db_flush(db);
        CHECK(is_race(e));
        db_undo(db);
        CHECK(db_close(db) == OK);
    }
    atomic_fetch_add(&threads_ended, 1);
}

static atomic_bool working;

static void end_and_begin(void *arg)
{
    (void)arg;
    while (atomic_load(&working)) {
        begin_owner();
        thread_sleep(1);
        end_owner();
    }
    atomic_fetch_add(&threads_ended, 1);
}

static void test_threads(Database *shared)
{
    char name[4];

    atomic_store(&working, true);
    CHECK(thread_create("owner", end_and_begin, NULL, STACK, PRIORITY_NORMAL));
    for (intptr_t i = 0; i < WORKERS; i++)
        CHECK(thread_create("worker", work, (void *)i, STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&threads_ended) == WORKERS);
    CHECK(atomic_load(&threads_ended) == WORKERS);
    atomic_store(&working, false);
    wait_threads(WORKERS + 1);
    for (int i = 0; i < NAMES; i++) {
        snprintf(name, sizeof name, "n%d", i);
        CHECK(is_race(remove_name(shared, name)));
    }
    CHECK(read_value("things") == 0 && read_value("folders") == 1);
}

static void end_at_once(void *arg)
{
    (void)arg;
    atomic_fetch_add(&threads_ended, 1);
}

/* On the Nano the stack of a thread that ended is freed when the next one is created. So this
 * always leaves one, and the results of two calls can be compared. */
static size_t free_without_threads(void)
{
    CHECK(thread_create("last", end_at_once, NULL, STACK, PRIORITY_NORMAL));
    wait_threads(1);
    return mem_free_size();
}

void kernel_main(void)
{
    lock_init(&owner_lock);
    resolver_init();
    ramdisk_init();
    ipc_init();
    Place *place = resolver_add("test", open_owned, NULL);
    CHECK(place);
    waits_set_stopped(count_sleep);
    Database *shared = open_db("/shared");
    size_t before = free_without_threads();
    test_types(shared);
    test_streams(shared);
    test_blocks(shared);
    test_databases(shared);
    test_large_database(shared);
    test_removing(shared);
    test_end_of_owner(shared);
    test_two_owners();
    test_no_memory(shared);
    measure(shared, 2 * KB);
    measure(shared, 100 * KB);
    test_threads(shared);
    size_t after = free_without_threads();
    for (int i = 0; i < 100 && after + KB <= before; i++) { /* some may not have ended yet */
        thread_sleep(10);
        after = free_without_threads();
    }
    CHECK(after + KB > before);
    CHECK(db_close(shared) == OK);
    waits_set_stopped(NULL);
    resolver_remove(place);
    test_end();
}
