/* The card itself, in /dev/sd: its bytes and its details, with cards in memory. */
#include "block.h"
#include "database.h"
#include "fs.h"
#include "memory-cards.h"
#include "resolver.h"
#include "stream.h"

#define SECTORS 1000 /* of each card: 512,000 bytes */
#define SIZE (SECTORS * 512u)
#define ROUNDS 100

static uint8_t *found; /* the board has no room for a static one */

/* ---- Help ---- */

static Error try_block(const char *path, unsigned how)
{
    Block *block;
    Error e = block_open(path, how, &block);

    if (e == OK)
        block_close(block);
    return e;
}

static bool becomes(const char *path, Error expected)
{
    WAIT_SOON(try_block(path, OPEN_READ) == expected);
    return try_block(path, OPEN_READ) == expected;
}

static Block *open_data(const char *path)
{
    Block *block;

    CHECK(block_open(path, OPEN_READ, &block) == OK);
    return block;
}

static Database *open_settings(const char *path)
{
    Database *db;

    CHECK(db_open(path, OPEN_READ, &db, NULL, 0) == OK);
    return db;
}

static bool is_mounted(const char *name)
{
    const char *n = fs_next(NULL);

    while (n && strcmp(n, name) != 0)
        n = fs_next(n);
    return n != NULL;
}

static void insert(Memory *c, const char *data, const char *name)
{
    put_in(c);
    CHECK(becomes(data, OK));
    if (name) {
        WAIT_SOON(is_mounted(name));
        CHECK(is_mounted(name));
    }
}

static void pull_out(Memory *c, const char *data)
{
    take_out(c);
    CHECK(becomes(data, ERROR_FILE_NOT_FOUND));
}

/* This part of the card, as it is in memory; what is past the end isn't given. */
static bool reads(Block *block, const Memory *c, uint64_t position, size_t size)
{
    uint64_t end = (uint64_t)c->sectors * 512;
    size_t expected = position >= end ? 0 : size < end - position ? size : (size_t)(end - position);
    size_t got = 1;

    memset(found, 0xee, expected + 1);
    return block_read(block, position, found, size, &got) == OK && got == expected &&
           memcmp(found, c->data + position % end, got) == 0 && found[got] == 0xee;
}

static bool has_text(Database *db, const char *key, const char *expected)
{
    char text[40];

    return db_get_text(db, key, text, sizeof text, NULL) == OK && strcmp(text, expected) == 0;
}

static bool has_key(Database *db, const char *key)
{
    char name[40], text[40];
    bool has = false;
    Keys *keys;
    Error e;

    CHECK(db_keys_start(db, "", &keys) == OK);
    do {
        DbValue value = { .text = text, .text_size = sizeof text };

        e = db_keys_next(keys, name, sizeof name, &value);
        has |= e == OK && strcmp(name, key) == 0;
    } while (e == OK);
    CHECK(e == ERROR_KEYS_END);
    db_keys_end(keys);
    return has;
}

/* ---- One card ---- */

static void test_folder(void)
{
    Database *db;
    int64_t size;
    bool read_only;

    CHECK(db_open("/dev/sd", OPEN_READ, &db, NULL, 0) == OK);
    CHECK(has_key(db, "data") && has_key(db, "settings") && !has_key(db, "free"));
    CHECK(has_text(db, "data/type", "block") && has_text(db, "settings/type", "database"));
    CHECK(db_get_int(db, "data/size", &size) == OK && size == SIZE);
    CHECK(db_get_bool(db, "data/read_only", &read_only) == OK && read_only);
    CHECK(db_close(db) == OK);
    CHECK(try_block("/dev/sd/other", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(try_block("/dev/sd/data/more", OPEN_READ) == ERROR_FILE_NOT_FOUND);
}

static void test_settings(void)
{
    Database *db = open_settings("/dev/sd/settings");
    int64_t number;
    bool read_only = true;

    CHECK(has_text(db, "name", "a name") && has_text(db, "maker", ""));
    CHECK(has_text(db, "serial_number", "0"));
    CHECK(db_get_int(db, "size", &number) == OK && number == SIZE);
    CHECK(db_get_bool(db, "read_only", &read_only) == OK && !read_only);
    CHECK(db_get_int(db, "other", &number) == ERROR_NOT_FOUND);
    CHECK(has_key(db, "name") && has_key(db, "maker") && has_key(db, "serial_number"));
    CHECK(has_key(db, "size") && has_key(db, "read_only") && has_key(db, "free"));
    CHECK(db_close(db) == OK);

    /* None can be changed. */
    if (db_open("/dev/sd/settings", OPEN_WRITE, &db, NULL, 0) == OK) {
        CHECK(db_set_text(db, "name", "x") == ERROR_FILE_READ_ONLY);
        CHECK(db_remove(db, "name") == ERROR_FILE_READ_ONLY);
        CHECK(has_text(db, "name", "a name") && db_close(db) == OK);
    }
}

static int64_t free_of(Database *db)
{
    int64_t free = -1;

    CHECK(db_get_int(db, "free", &free) == OK);
    return free;
}

static void test_free(void)
{
    Database *db = open_settings("/dev/sd/settings"), *sd;
    int64_t before = free_of(db), number;
    Block *file;

    CHECK(before > 0 && before < SIZE);
    CHECK(block_open("/sd/file", OPEN_WRITE | OPEN_CREATE, &file) == OK);
    CHECK(block_write(file, 0, found, 10000, NULL) == OK && block_close(file) == OK);
    CHECK(free_of(db) == before - 20 * 512); /* clusters of a sector */
    CHECK(db_open("/sd", OPEN_WRITE, &sd, NULL, 0) == OK);
    CHECK(db_remove(sd, "file") == OK && db_flush(sd) == OK && db_close(sd) == OK);
    CHECK(free_of(db) == before);

    /* Unmounted: what was open is gone, and there is no such key. */
    CHECK(fs_unmount("sd") == OK);
    CHECK(db_get_int(db, "size", &number) == ERROR_GONE);
    db_close(db);
    db = open_settings("/dev/sd/settings");
    CHECK(db_get_int(db, "free", &number) == ERROR_NOT_FOUND && !has_key(db, "free"));
    CHECK(db_get_int(db, "size", &number) == OK && number == SIZE);
    CHECK(fs_mount("sd") == OK && has_key(db, "free") && free_of(db) == before);
    CHECK(db_close(db) == OK);
}

static void test_data(void)
{
    static const struct {
        uint64_t position;
        size_t size;
    } parts[] = {
        { 0, SIZE }, { 0, 0 }, { 0, 1 }, { 0, 512 }, { 100, 200 }, { 700, 312 }, { 500, 24 },
        { 300, 1000 }, { 511, 514 }, { 512, 1024 }, { 1000, 70000 }, { 512, 65536 }, { 77, 200001 },
        { SIZE - 1, 1 }, { SIZE - 1, 10 }, { SIZE - 700, 1000 }, { SIZE - 512, 513 }, { SIZE, 10 },
        { SIZE + 1, 10 }, { UINT64_C(1) << 40, 10 }, { UINT64_MAX - 5, 3 }, { UINT64_MAX - 5, 100 },
        { UINT64_MAX, 1 },
    };
    Block *block = open_data("/dev/sd/data");
    uint64_t size;

    CHECK(block_size(block, &size) == OK && size == SIZE);
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++)
        CHECK(reads(block, &cards[0], parts[i].position, parts[i].size));
    CHECK(block_close(block) == OK);
}

static void test_refused(void)
{
    uint8_t *before = mem_alloc(SIZE);
    Block *block;
    Stream *stream;
    void *memory;

    CHECK(before != NULL && fs_unmount("sd") == OK);
    memcpy(before, cards[0].data, SIZE);
    CHECK(try_block("/dev/sd/data", OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    CHECK(try_block("/dev/sd/data", OPEN_WRITE | OPEN_EMPTY) == ERROR_FILE_READ_ONLY);
    CHECK(try_block("/dev/sd/data", OPEN_WRITE | OPEN_NEW) != OK);
    CHECK(stream_open("/dev/sd/data", OPEN_READ, &stream, 0) == ERROR_WRONG_TYPE);
    block = open_data("/dev/sd/data");
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(block_resize(block, 10) == ERROR_FILE_READ_ONLY);
    CHECK(block_map(block, &memory) == ERROR_NOT_SUPPORTED);
    CHECK(block_close(block) == OK && memcmp(before, cards[0].data, SIZE) == 0);
    mem_free(before);

    /* A card that isn't mounted has its bytes all the same. */
    block = open_data("/dev/sd/data");
    CHECK(reads(block, &cards[0], 0, SIZE));
    CHECK(fs_mount("sd") == OK && reads(block, &cards[0], 0, SIZE)); /* mounting changes nothing */
    CHECK(fs_unmount("sd") == OK && block_read(block, 0, found, 1, NULL) == ERROR_GONE);
    block_close(block);
    CHECK(fs_mount("sd") == OK);
}

static void test_taken_out(void)
{
    Block *block = open_data("/dev/sd/data");
    Database *db = open_settings("/dev/sd/settings");
    uint64_t size;

    pull_out(&cards[0], "/dev/sd/data");
    CHECK(block_read(block, 0, found, 1, NULL) == ERROR_GONE);
    insert(&cards[0], "/dev/sd/data", "sd");
    CHECK(block_read(block, 0, found, 1, NULL) == ERROR_GONE);
    CHECK(block_size(block, &size) == ERROR_GONE && !has_text(db, "name", "a name"));
    block_close(block);
    db_close(db);
    block = open_data("/dev/sd/data");
    CHECK(reads(block, &cards[0], 0, SIZE));

    /* Another card, at once. */
    take_out(&cards[0]);
    put_in(&cards[1]);
    CHECK(block_read(block, 0, found, 1, NULL) == ERROR_GONE);
    block_close(block);
    CHECK(becomes("/dev/sd/data", OK));
    db = open_settings("/dev/sd/settings");
    CHECK(has_text(db, "serial_number", "100") && db_close(db) == OK);
    block = open_data("/dev/sd/data");
    CHECK(reads(block, &cards[1], 0, SIZE) && block_close(block) == OK);
    pull_out(&cards[1], "/dev/sd/data");
    insert(&cards[0], "/dev/sd/data", "sd");
}

/* ---- Other cards ---- */

static void test_kinds(void)
{
    Block *block, *second;
    Database *db;
    bool read_only = false;
    int64_t number;

    /* Without a format, and only to read. */
    memset(cards[2].data, 0x5a, SIZE);
    cards[2].read_only = true;
    insert(&cards[2], "/dev/sd2/data", NULL);
    second = open_data("/dev/sd2/data");
    db = open_settings("/dev/sd2/settings");
    CHECK(reads(second, &cards[2], 0, SIZE));
    CHECK(db_get_bool(db, "read_only", &read_only) == OK && read_only);
    CHECK(db_get_int(db, "free", &number) == ERROR_NOT_FOUND && !has_key(db, "free"));
    CHECK(db_close(db) == OK);

    /* Each its own bytes. */
    block = open_data("/dev/sd/data");
    CHECK(reads(block, &cards[0], 0, 100000) && reads(second, &cards[2], 0, 100000));
    CHECK(block_close(block) == OK && block_close(second) == OK);
    pull_out(&cards[2], "/dev/sd2/data");

    /* Sectors of another size. */
    cards[2].sector_size = 4096;
    put_in(&cards[2]);
    CHECK(becomes("/dev/sd2/data", ERROR_NOT_SUPPORTED));
    CHECK(db_open("/dev/sd2/settings", OPEN_READ, &db, NULL, 0) == ERROR_NOT_SUPPORTED);
    pull_out(&cards[2], "/dev/sd2/data");
}

/* ---- Restarts ---- */

static void test_restarts(void)
{
    Block *block = open_data("/dev/sd/data");
    PartCounts before, after;

    part_counts(&driver.common.part, &before);
    atomic_store(&unanswered, 1);
    CHECK(reads(block, &cards[0], 100, 200000));
    part_counts(&driver.common.part, &after);
    CHECK(after.restarts == before.restarts + 1);

    /* The driver fails for good. */
    atomic_store(&start_fails, true);
    atomic_store(&unanswered, 1);
    CHECK(block_read(block, 0, found, SIZE, NULL) != OK);
    CHECK(becomes("/dev/sd/data", ERROR_FILE_NOT_FOUND));
    CHECK(block_read(block, 0, found, 1, NULL) == ERROR_GONE);
    block_close(block);
    atomic_store(&start_fails, false);
    CHECK(driver_restart(&driver.common) == OK && becomes("/dev/sd/data", OK));
    WAIT_SOON(is_mounted("sd"));
    CHECK(is_mounted("sd"));
}

/* ---- Several threads ---- */

static atomic_int ended;
static atomic_bool whole_read;

static void read_whole(void *arg)
{
    Block *block = open_data("/dev/sd/data");
    size_t got = 0;

    (void)arg;
    CHECK(block_read(block, 0, found, SIZE, &got) == OK && got == SIZE);
    atomic_store(&whole_read, true);
    CHECK(block_close(block) == OK);
    atomic_fetch_add(&ended, 1);
}

/* A long read doesn't keep the files waiting until its end. */
static void test_turns(void)
{
    uint8_t written[600], read[600];
    Block *file;

    for (size_t i = 0; i < sizeof written; i++)
        written[i] = (uint8_t)(i * 7);
    CHECK(block_open("/sd/turns", OPEN_WRITE | OPEN_CREATE, &file) == OK);
    atomic_store(&ended, 0);
    atomic_store(&cards[0].slow, true);
    CHECK(thread_create("reader", read_whole, NULL, 8192, PRIORITY_NORMAL) != NULL);
    thread_sleep(5); /* it is in its first piece */
    CHECK(block_write(file, 0, written, sizeof written, NULL) == OK);
    CHECK(block_read(file, 0, read, sizeof read, NULL) == OK);
    CHECK(!atomic_load(&whole_read));
    CHECK(memcmp(written, read, sizeof read) == 0);
    WAIT_SOON(atomic_load(&ended) == 1);
    CHECK(atomic_load(&ended) == 1);
    atomic_store(&cards[0].slow, false);
    CHECK(block_close(file) == OK);
}

static void open_often(void *arg)
{
    uint8_t *some = mem_alloc(2000);

    (void)arg;
    CHECK(some != NULL);
    for (int i = 0; i < ROUNDS; i++) {
        Block *block;
        Database *db;
        int64_t size;
        Error e = block_open("/dev/sd/data", OPEN_READ, &block);

        if (e == OK) {
            e = block_read(block, 100, some, 2000, NULL);
            CHECK(e == OK || e == ERROR_GONE);
            block_close(block);
        } else {
            CHECK(e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE);
        }
        if (db_open("/dev/sd/settings", OPEN_READ, &db, NULL, 0) == OK) {
            e = db_get_int(db, "free", &size);
            CHECK(e == OK || e == ERROR_GONE || e == ERROR_NOT_FOUND);
            db_close(db);
        }
        thread_sleep(1);
    }
    mem_free(some);
    atomic_fetch_add(&ended, 1);
}

static void run_often(void)
{
    atomic_store(&ended, 0);
    for (int i = 0; i < 2; i++)
        CHECK(thread_create("opener", open_often, NULL, 8192, PRIORITY_NORMAL) != NULL);
    for (uint64_t start = time_now_us(); atomic_load(&ended) < 2 && time_now_us() - start < SOON_US;) {
        take_out(&cards[0]);
        thread_sleep(3);
        put_in(&cards[0]);
        thread_sleep(7);
    }
    CHECK(atomic_load(&ended) == 2);
    CHECK(becomes("/dev/sd/data", OK));
    WAIT_SOON(is_mounted("sd"));
    CHECK(is_mounted("sd"));
}

/* Fewer bytes lost than one for each round. */
static void test_threads(void)
{
    MemInfo before, after;

    run_often();
    mem_info(&before);
    run_often();
    mem_info(&after);
    WAIT_SOON((mem_info(&after), after.free + ROUNDS * 8 > before.free));
    CHECK(after.free + ROUNDS * 8 > before.free);
}

void kernel_main(void)
{
    found = mem_alloc(SIZE + 1);
    CHECK(found != NULL);
    for (size_t i = 0; i < 3; i++) {
        make_card(&cards[i], SECTORS, 1);
        for (size_t at = SIZE / 2; at < SIZE; at++) /* in free space */
            cards[i].data[at] = (uint8_t)(at * 31 + at / 512 + i);
    }
    resolver_init();
    fs_init();
    drivers_start(drivers);
    fs_start();
    CHECK(try_block("/dev/sd/data", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    insert(&cards[0], "/dev/sd/data", "sd");
    test_folder();
    test_settings();
    test_free();
    test_data();
    test_refused();
    test_taken_out();
    test_kinds();
    test_restarts();
    test_turns();
    test_threads();
    drivers_stop();
    test_end();
}
