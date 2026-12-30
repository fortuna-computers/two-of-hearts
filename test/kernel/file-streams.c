/* Files as streams and as blocks: in /tmp, in a card in memory, and in /rom. */
#include "block.h"
#include "database.h"
#include "stream.h"

#include "card-files.h"
#include "fs.h"
#include "log.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "resolver.h"
#include "rom.h"

#define STACK 16384
#define MB (1024 * 1024)

static const char *folder; /* where the files of a test are: "/tmp" or "/sd" */

/* ---- Help ---- */

/* The last one is good until it is called again. Only for the thread of the test. */
static const char *path_of(const char *name)
{
    static char path[64];

    snprintf(path, sizeof path, "%s/%s", folder, name);
    return path;
}

static Stream *open_stream(const char *name, unsigned how)
{
    Stream *stream;
    Error e = stream_open(path_of(name), how, &stream, FOREVER);

    CHECK(e == OK && stream);
    if (e != OK)
        test_end();
    return stream;
}

static Block *open_block(const char *name, unsigned how)
{
    Block *block;
    Error e = block_open(path_of(name), how, &block);

    CHECK(e == OK && block);
    if (e != OK)
        test_end();
    return block;
}

static bool writes(Stream *stream, const char *text)
{
    size_t written;

    return stream_write(stream, text, strlen(text), &written, 0) == OK && written == strlen(text);
}

/* The next read of 40 bytes gives just this. */
static bool reads(Stream *stream, const char *text)
{
    char got[40];
    size_t size;

    return stream_read(stream, got, sizeof got, &size, 0) == OK && size == strlen(text) &&
           memcmp(got, text, size) == 0;
}

static bool is_at(Stream *stream, uint64_t expected)
{
    uint64_t position;

    return stream_move(stream, 0, FROM_HERE, &position) == OK && position == expected;
}

/* All of the file; size is that of the text, which may have zeros. */
static bool has(const char *name, const char *text, size_t size)
{
    Block *block = open_block(name, OPEN_READ);
    char got[64];
    size_t count;
    uint64_t whole;
    bool same = block_read(block, 0, got, sizeof got, &count) == OK && count == size &&
                memcmp(got, text, size) == 0 && block_size(block, &whole) == OK && whole == size;

    CHECK(block_close(block) == OK);
    return same;
}

#define HAS(name, text) has(name, text, sizeof text - 1)

static void change_folder(const char *name, const char *new_name)
{
    Database *db;

    CHECK(db_open(folder, OPEN_WRITE, &db, NULL, 0) == OK);
    CHECK((new_name ? db_move(db, name, db, new_name, true) : db_remove(db, name)) == OK);
    CHECK(db_close(db) == OK);
}

static void remove_file(const char *name)
{
    change_folder(name, NULL);
}

/* ---- One thread ---- */

static void test_ways(void)
{
    Stream *stream;
    size_t written = 9;

    CHECK(stream_open(path_of("ways"), OPEN_WRITE, &stream, 0) == ERROR_FILE_NOT_FOUND && !stream);
    stream = open_stream("ways", OPEN_WRITE | OPEN_NEW);
    CHECK(writes(stream, "0123456789") && is_at(stream, 10) && stream_flush(stream, NULL) == OK);
    CHECK(stream_close(stream) == OK && HAS("ways", "0123456789"));
    CHECK(stream_open(path_of("ways"), OPEN_WRITE | OPEN_NEW, &stream, 0) == ERROR_FILE_EXISTS);
    CHECK(stream_open(path_of("ways"), OPEN_END, &stream, 0) == ERROR_BAD_REQUEST);

    /* From the start, over what is there. */
    stream = open_stream("ways", OPEN_WRITE | OPEN_CREATE);
    CHECK(writes(stream, "abc") && writes(stream, "d") && HAS("ways", "abcd456789"));
    CHECK(reads(stream, "456789") && is_at(stream, 10));
    stream_close(stream);

    /* At the end, wherever the position is; then that is the end. */
    stream = open_stream("ways", OPEN_WRITE | OPEN_END);
    CHECK(is_at(stream, 0) && reads(stream, "abcd456789"));
    CHECK(stream_move(stream, 2, FROM_START, NULL) == OK && writes(stream, "!"));
    CHECK(is_at(stream, 11) && HAS("ways", "abcd456789!"));
    CHECK(stream_move(stream, 0, FROM_START, NULL) == OK && writes(stream, "") && is_at(stream, 11));
    stream_close(stream);

    stream = open_stream("ways", OPEN_WRITE | OPEN_EMPTY);
    CHECK(HAS("ways", "") && writes(stream, "new") && HAS("ways", "new"));
    CHECK(stream_write(stream, NULL, 1, &written, 0) == ERROR_BAD_REQUEST && written == 0);
    CHECK(stream_write(stream, NULL, 0, NULL, 0) == OK && stream_write(stream, "x", 1, NULL, 0) == OK);
    stream_close(stream);
    CHECK(HAS("ways", "newx"));
    remove_file("ways");
}

static void test_move(void)
{
    Stream *stream = open_stream("move", OPEN_WRITE | OPEN_NEW);
    uint64_t position = 7;

    CHECK(writes(stream, "0123456789"));
    CHECK(stream_move(stream, -3, FROM_END, &position) == OK && position == 7);
    CHECK(reads(stream, "789"));
    CHECK(stream_move(stream, -9, FROM_HERE, &position) == OK && position == 1);
    CHECK(stream_move(stream, 3, FROM_HERE, NULL) == OK && reads(stream, "456789"));

    /* What can't be leaves it where it was. */
    CHECK(stream_move(stream, -1, FROM_START, &position) == ERROR_BAD_REQUEST && position == 1);
    CHECK(stream_move(stream, -11, FROM_END, NULL) == ERROR_BAD_REQUEST);
    CHECK(stream_move(stream, INT64_MIN, FROM_HERE, NULL) == ERROR_BAD_REQUEST && is_at(stream, 10));
    CHECK(stream_move(stream, INT64_MAX, FROM_START, NULL) == OK);
    CHECK(stream_move(stream, INT64_MAX, FROM_HERE, NULL) == OK && is_at(stream, UINT64_MAX - 1));
    CHECK(stream_move(stream, 1, FROM_HERE, NULL) == ERROR_BAD_REQUEST);
    CHECK(stream_read(stream, &(char){ 0 }, 1, NULL, 0) == ERROR_STREAM_END);
    CHECK(stream_write(stream, "ab", 2, NULL, 0) == ERROR_FILE_TOO_BIG &&
          is_at(stream, UINT64_MAX - 1));

    /* The gap. */
    CHECK(stream_move(stream, 3, FROM_END, &position) == OK && position == 13);
    CHECK(stream_read(stream, &(char){ 0 }, 1, NULL, 0) == ERROR_STREAM_END);
    CHECK(HAS("move", "0123456789") && writes(stream, "x"));
    CHECK(HAS("move", "0123456789\0\0\0x"));
    stream_close(stream);
    remove_file("move");
}

static void test_block(void)
{
    Block *block = open_block("block", OPEN_WRITE | OPEN_NEW), *reader;
    char got[8];
    size_t count = 9;
    uint64_t size;

    CHECK(block_open(path_of("block"), OPEN_WRITE | OPEN_END, &reader) == ERROR_BAD_REQUEST &&
          !reader);
    CHECK(block_open(path_of("block"), OPEN_WRITE | OPEN_NEW, &reader) == ERROR_FILE_EXISTS);
    CHECK(block_read(block, 0, got, sizeof got, &count) == OK && count == 0);
    CHECK(block_write(block, 2, "cd", 2, &count) == OK && count == 2 && HAS("block", "\0\0cd"));
    CHECK(block_write(block, AT_END, "ef", 2, NULL) == OK && HAS("block", "\0\0cdef"));
    CHECK(block_read(block, 3, got, sizeof got, &count) == OK && count == 3 &&
          memcmp(got, "def", 3) == 0);
    CHECK(block_read(block, 6, got, sizeof got, &count) == OK && count == 0);
    CHECK(block_read(block, AT_END, got, sizeof got, &count) == OK && count == 0);
    CHECK(block_read(block, 0, NULL, 1, &count) == ERROR_BAD_REQUEST);
    CHECK(block_write(block, 0, NULL, 1, &count) == ERROR_BAD_REQUEST && count == 0);
    CHECK(block_write(block, AT_END - 1, "xy", 2, &count) == ERROR_FILE_TOO_BIG && count == 0);
    CHECK(block_resize(block, 3) == OK && HAS("block", "\0\0c"));
    CHECK(block_resize(block, 5) == OK && HAS("block", "\0\0c\0\0"));
    CHECK(block_size(block, &size) == OK && size == 5 && block_flush(block, NULL) == OK);

    /* The same resource, which can be written: the resolver itself must refuse. */
    reader = open_block("block", OPEN_READ);
    count = 9;
    CHECK(block_write(reader, 0, "x", 1, &count) == ERROR_FILE_READ_ONLY && count == 0);
    CHECK(block_resize(reader, 0) == ERROR_FILE_READ_ONLY && HAS("block", "\0\0c\0\0"));
    CHECK(block_close(reader) == OK && block_close(block) == OK);
    block = open_block("block", OPEN_WRITE | OPEN_EMPTY);
    CHECK(HAS("block", "") && block_close(block) == OK);
    remove_file("block");
}

/* One file, open in several ways at once. */
static void test_shared(void)
{
    Stream *one = open_stream("shared", OPEN_WRITE | OPEN_NEW), *other, *reader;
    Block *block = open_block("shared", OPEN_WRITE);

    other = open_stream("shared", OPEN_WRITE);
    reader = open_stream("shared", OPEN_READ);
    CHECK(writes(one, "first") && reads(other, "first") && reads(reader, "first"));
    CHECK(block_write(block, 5, " second", 7, NULL) == OK);
    CHECK(reads(other, " second") && is_at(one, 5) && writes(one, "-") && is_at(other, 12));
    CHECK(reads(reader, "-second") && HAS("shared", "first-second"));
    CHECK(stream_write(reader, "x", 1, NULL, 0) == ERROR_FILE_READ_ONLY && is_at(reader, 12));

    /* The end, until it grows. */
    CHECK(stream_read(reader, &(char){ 0 }, 1, NULL, FOREVER) == ERROR_STREAM_END);
    CHECK(stream_read(reader, &(char){ 0 }, 1, NULL, 0) == ERROR_STREAM_END);
    CHECK(stream_read(reader, NULL, 0, NULL, 0) == OK);
    CHECK(block_write(block, AT_END, "!", 1, NULL) == OK && reads(reader, "!"));
    CHECK(stream_read(reader, &(char){ 0 }, 1, NULL, 0) == ERROR_STREAM_END);

    /* Always ready, also what would be an error. */
    StreamWait waits[] = { { .stream = reader, .wanted = WAIT_READ },
                           { .stream = reader, .wanted = WAIT_WRITE },
                           { .stream = one, .wanted = WAIT_WRITE } };
    CHECK(stream_wait(waits, 3, FOREVER) == OK);
    CHECK(waits[0].ready && waits[1].ready && waits[2].ready);

    char sender[SENDER_SIZE] = "x", got;
    CHECK(stream_move(reader, 0, FROM_START, NULL) == OK);
    CHECK(stream_read_from(reader, &got, 1, NULL, sender, sizeof sender, 0) == OK && got == 'f' &&
          !sender[0]);
    stream_close(one);
    stream_close(other);
    stream_close(reader);
    block_close(block);
    remove_file("shared");
}

/* Who has it open goes on, whatever happens to its name. */
static void test_names(void)
{
    Stream *stream = open_stream("name", OPEN_WRITE | OPEN_NEW), *new;
    Block *block = open_block("name", OPEN_WRITE);

    CHECK(writes(stream, "old"));
    change_folder("name", "renamed");
    CHECK(writes(stream, "er") && HAS("renamed", "older"));
    remove_file("renamed");
    CHECK(writes(stream, " still") && block_write(block, AT_END, "!", 1, NULL) == OK);
    new = open_stream("renamed", OPEN_WRITE | OPEN_NEW);
    CHECK(writes(new, "another") && stream_move(stream, 0, FROM_START, NULL) == OK);
    CHECK(reads(stream, "older still!") && HAS("renamed", "another"));
    stream_close(stream);
    stream_close(new);
    block_close(block);
    remove_file("renamed");
}

/* ---- Several threads ---- */

#define LINES 1000 /* of each thread */
#define LINE 16    /* bytes */
#define STREAMS 4
#define WRITERS 6  /* the rest write with AT_END */
#define READERS 4
#define NUMBERS 5000

static atomic_int ended;
static char path_for_threads[64];

static void append_lines(void *arg)
{
    int number = *(int *)arg;
    Stream *stream = NULL;
    Block *block = NULL;
    char line[LINE + 1];

    if (number < STREAMS)
        CHECK(stream_open(path_for_threads, OPEN_WRITE | OPEN_END, &stream, 0) == OK);
    else
        CHECK(block_open(path_for_threads, OPEN_WRITE, &block) == OK);
    for (int i = 0; i < LINES && (stream || block); i++) {
        snprintf(line, sizeof line, "%d %04d abcdefg\n", number, i);
        CHECK((stream ? stream_write(stream, line, LINE, NULL, 0)
                      : block_write(block, AT_END, line, LINE, NULL)) == OK);
    }
    if (stream)
        stream_close(stream);
    if (block)
        block_close(block);
    atomic_fetch_add(&ended, 1);
}

static void wait_for_threads(int count)
{
    WAIT_SOON(atomic_load(&ended) == count);
    CHECK(atomic_load(&ended) == count);
    if (atomic_load(&ended) != count)
        test_end();
}

static void test_appending(void)
{
    static int numbers[WRITERS];
    int next[WRITERS] = { 0 }, wrong = 0;
    char line[LINE + 1] = "", expected[LINE + 1];
    size_t got;

    stream_close(open_stream("lines", OPEN_WRITE | OPEN_NEW));
    strcpy(path_for_threads, path_of("lines"));
    atomic_store(&ended, 0);
    for (int i = 0; i < WRITERS; i++) {
        numbers[i] = i;
        CHECK(thread_create("append", append_lines, &numbers[i], STACK, PRIORITY_NORMAL));
    }
    wait_for_threads(WRITERS);

    Stream *stream = open_stream("lines", OPEN_READ);
    for (int i = 0; i < WRITERS * LINES; i++) {
        CHECK(stream_read(stream, line, LINE, &got, 0) == OK && got == LINE);
        int writer = line[0] - '0';
        if (writer < 0 || writer >= WRITERS) {
            wrong++;
            continue;
        }
        snprintf(expected, sizeof expected, "%d %04d abcdefg\n", writer, next[writer]++);
        wrong += strcmp(line, expected) != 0;
    }
    CHECK(wrong == 0 && stream_read(stream, line, 1, &got, 0) == ERROR_STREAM_END);
    stream_close(stream);
    remove_file("lines");
}

static atomic_uchar times_read[NUMBERS];

static void read_numbers(void *arg)
{
    uint32_t number;
    size_t got;
    Error e;

    while ((e = stream_read(arg, &number, sizeof number, &got, 0)) == OK) {
        CHECK(got == sizeof number && number < NUMBERS);
        if (number < NUMBERS)
            atomic_fetch_add(&times_read[number], 1);
    }
    CHECK(e == ERROR_STREAM_END);
    atomic_fetch_add(&ended, 1);
}

static void test_sharing_position(void)
{
    Stream *stream = open_stream("numbers", OPEN_WRITE | OPEN_NEW);
    int wrong = 0;

    for (uint32_t i = 0; i < NUMBERS; i++) {
        atomic_store(&times_read[i], 0);
        CHECK(stream_write(stream, &i, sizeof i, NULL, 0) == OK);
    }
    CHECK(stream_move(stream, 0, FROM_START, NULL) == OK);
    atomic_store(&ended, 0);
    for (int i = 0; i < READERS; i++)
        CHECK(thread_create("read", read_numbers, stream, STACK, PRIORITY_NORMAL));
    wait_for_threads(READERS);
    for (int i = 0; i < NUMBERS; i++)
        wrong += atomic_load(&times_read[i]) != 1;
    CHECK(wrong == 0);
    stream_close(stream);
    remove_file("numbers");
}

/* ---- Only in one place ---- */

static void set_keep_free(size_t bytes)
{
    ValueData data = { .type = VALUE_UNSIGNED, .unsigned_number = bytes };
    PartValue value;

    CHECK(part_value_find(part_find("ramdisk"), "keep_free", &value));
    CHECK(part_value_change(&value, &data) == OK);
}

static void test_full(void)
{
    enum { SIZE = 200000 };
    char *data = mem_alloc(SIZE);
    Stream *stream = open_stream("full", OPEN_WRITE | OPEN_NEW),
           *end = open_stream("full", OPEN_WRITE | OPEN_END);
    Block *block = open_block("full", OPEN_WRITE);
    size_t written = 0;
    uint64_t size;

    memset(data, 'a', SIZE);
    CHECK(writes(stream, "start"));
    set_keep_free(mem_free_size() - SIZE / 2);
    CHECK(stream_write(stream, data, SIZE, &written, 0) == ERROR_FILE_NO_SPACE);
    CHECK(written > 0 && written < SIZE && is_at(stream, 5 + written));
    CHECK(block_size(block, &size) == OK && size == 5 + written);
    CHECK(stream_write(end, "x", 1, &written, 0) == ERROR_FILE_NO_SPACE && written == 0);
    CHECK(block_write(block, AT_END, "x", 1, &written) == ERROR_FILE_NO_SPACE && written == 0);
    CHECK(block_resize(block, size + SIZE) == ERROR_FILE_NO_SPACE);
    set_keep_free(2 * MB);
    CHECK(writes(end, "x") && is_at(end, size + 1) && is_at(stream, size));
    stream_close(stream);
    stream_close(end);
    block_close(block);
    mem_free(data);
    remove_file("full");
}

static void test_wrong_types(void)
{
    static const char *const wrong[] = { "/", "/dev", "/tmp", "/dev/other/stream" };
    static const char *const only_block = "/dev/other/block";
    Stream *stream;
    Block *block;
    char byte;
    size_t count;
    uint64_t size;

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(block_open(wrong[i], OPEN_READ, &block) == ERROR_WRONG_TYPE && !block);
    CHECK(block_open("/dev/other/database", OPEN_READ, &block) == ERROR_NOT_SUPPORTED && !block); /* no values */
    CHECK(stream_open("/tmp", OPEN_READ, &stream, 0) == ERROR_WRONG_TYPE && !stream);
    CHECK(stream_open(only_block, OPEN_READ, &stream, 0) == ERROR_WRONG_TYPE);

    /* A block whose module can do nothing. */
    CHECK(block_open(only_block, OPEN_WRITE, &block) == OK);
    CHECK(block_read(block, 0, &byte, 1, &count) == ERROR_NOT_SUPPORTED && count == 0);
    CHECK(block_write(block, 0, "x", 1, &count) == ERROR_NOT_SUPPORTED && count == 0);
    CHECK(block_write(block, AT_END, "x", 1, NULL) == ERROR_NOT_SUPPORTED);
    CHECK(block_size(block, &size) == ERROR_NOT_SUPPORTED);
    CHECK(block_resize(block, 1) == ERROR_NOT_SUPPORTED && block_flush(block, NULL) == OK);
    CHECK(block_close(block) == OK);

    CHECK(stream_open("/dev/other/stream", OPEN_READ, &stream, 0) == OK);
    CHECK(stream_move(stream, 0, FROM_START, NULL) == ERROR_NOT_SUPPORTED);
    CHECK(stream_flush(stream, NULL) == OK && stream_close(stream) == OK);
}

static Error open_other(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource stream = { .type = RESOURCE_STREAM }, block = { .type = RESOURCE_BLOCK },
                    database = { .type = RESOURCE_DATABASE };

    (void)instance;
    (void)how;
    *resource = strcmp(inside, "stream") == 0  ? &stream
                : strcmp(inside, "block") == 0 ? &block
                                               : &database;
    return OK;
}

/* Without a good image there is nothing to read. */
static void test_rom(void)
{
    Stream *stream;
    Block *block;
    char got[20];
    size_t count;
    uint64_t position;
    Error e = stream_open("/rom/A.txt", OPEN_READ, &stream, 0);

    /* The Nano has the daily one. */
    if (e == ERROR_GONE || e == ERROR_FILE_NOT_FOUND) {
        log_info("test", "not the tests' image of /rom");
        return;
    }
    CHECK(e == OK && reads(stream, "capital"));
    CHECK(stream_write(stream, "x", 1, NULL, 0) == ERROR_FILE_READ_ONLY);
    CHECK(stream_move(stream, -3, FROM_END, &position) == OK && position == 4);
    CHECK(reads(stream, "tal") && stream_read(stream, got, 1, NULL, 0) == ERROR_STREAM_END);
    CHECK(stream_flush(stream, NULL) == OK && stream_close(stream) == OK);
    CHECK(block_open("/rom/A.txt", OPEN_READ, &block) == OK);
    CHECK(block_read(block, 3, got, sizeof got, &count) == OK && count == 4 &&
          memcmp(got, "ital", 4) == 0);
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY && block_close(block) == OK);
    CHECK(stream_open("/rom/A.txt", OPEN_WRITE, &stream, 0) == ERROR_FILE_READ_ONLY && !stream);
    CHECK(block_open("/rom/new", OPEN_WRITE | OPEN_CREATE, &block) == ERROR_FILE_READ_ONLY);
}

static void test_card_gone(void)
{
    Stream *stream = open_stream("gone", OPEN_WRITE | OPEN_NEW), *lost;
    Block *block = open_block("gone", OPEN_WRITE);
    StreamWait wait = { .stream = stream, .wanted = WAIT_READ };
    char byte;
    size_t count = 9;
    uint64_t number;

    CHECK(writes(stream, "abc") && stream_flush(stream, NULL) == OK);
    take_out(&cards[0]);
    WAIT_SOON(stream_open("/sd/gone", OPEN_READ, &lost, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(stream_read(stream, &byte, 1, &count, FOREVER) == ERROR_GONE && count == 0);
    CHECK(stream_write(stream, "x", 1, &count, FOREVER) == ERROR_GONE && count == 0);
    CHECK(stream_move(stream, 0, FROM_START, &number) == ERROR_GONE);
    CHECK(stream_flush(stream, NULL) == ERROR_GONE);
    CHECK(stream_wait(&wait, 1, FOREVER) == OK && wait.ready);
    CHECK(block_read(block, 0, &byte, 1, &count) == ERROR_GONE && count == 0);
    CHECK(block_write(block, AT_END, "x", 1, &count) == ERROR_GONE && count == 0);
    CHECK(block_size(block, &number) == ERROR_GONE && block_resize(block, 0) == ERROR_GONE);
    CHECK(block_flush(block, NULL) == ERROR_GONE);
    CHECK(stream_close(stream) == OK && block_close(block) == OK);
    put_in(&cards[0]);
    WAIT_SOON(stream_open("/sd/gone", OPEN_READ, &stream, 0) == OK);
    CHECK(stream && reads(stream, "abc") && stream_close(stream) == OK);
    remove_file("gone");
}

static bool answers(const char *path, Error expected, const char *text)
{
    Part *part = part_find("resolver");
    char answer[24];
    Error e = part_action_run(part, part_action_find(part, "read"), &path, 1, answer,
                              sizeof answer);

    return e == expected && strcmp(answer, text) == 0;
}

static void test_action(void)
{
    Stream *stream = open_stream("text", OPEN_WRITE | OPEN_NEW);

    CHECK(answers("/tmp/text", ERROR_STREAM_END, ""));
    CHECK(writes(stream, "a line\n") && answers("/tmp/text", OK, "a line\\x0a"));
    CHECK(answers("/tmp/text", OK, "a line\\x0a")); /* nothing was taken */
    stream_close(stream);
    remove_file("text");
}

/* ---- Leaks and speed ---- */

static void test_leaks(void)
{
    size_t before = 0;

    for (int i = 0; i < 101; i++) {
        if (i == 1) /* the first may leave something for the next ones */
            before = mem_free_size();
        Stream *stream = open_stream("leak", OPEN_WRITE | OPEN_NEW);
        Block *block = open_block("leak", OPEN_READ), *none;

        CHECK(writes(stream, "abc") && stream_write(stream, NULL, 1, NULL, 0) != OK);
        CHECK(block_open(folder, OPEN_READ, &none) == ERROR_WRONG_TYPE);
        CHECK(block_open(path_of("none"), OPEN_READ, &none) == ERROR_FILE_NOT_FOUND);
        stream_close(stream);
        block_close(block);
        remove_file("leak");
    }
    CHECK(mem_free_size() + 4096 > before);
}

static unsigned kb_per_s(uint64_t us)
{
    return (unsigned)((uint64_t)MB * 1000000 / 1024 / (us ? us : 1));
}

/* For the log only: 1 MB in pieces of 4 KB, through the stream and from the module alone. */
static void measure(void)
{
    enum { PIECE = 4096 };
    char *data = mem_alloc(PIECE);
    Stream *stream = open_stream("speed", OPEN_WRITE | OPEN_NEW);
    OpenResource *open;
    Resource *resource;
    size_t got;
    uint64_t start, alone;

    memset(data, 1, PIECE);
    for (int at = 0; at < MB; at += PIECE)
        CHECK(stream_write(stream, data, PIECE, NULL, 0) == OK);
    CHECK(stream_flush(stream, NULL) == OK && stream_move(stream, 0, FROM_START, NULL) == OK);
    CHECK(resolver_open(path_of("speed"), OPEN_READ, &open) == OK);
    CHECK(resolver_begin(open, &resource) == OK);
    start = time_now_us();
    for (uint64_t at = 0; at < MB; at += PIECE)
        CHECK(resource->read_at(resource, at, data, PIECE, &got) == OK && got == PIECE);
    alone = time_now_us() - start;
    resolver_end(open);
    resolver_close(open);
    start = time_now_us();
    for (int at = 0; at < MB; at += PIECE)
        CHECK(stream_read(stream, data, PIECE, &got, 0) == OK && got == PIECE);
    log_info("test", "%s: %u KB/s as a stream, %u KB/s from the module", folder,
             kb_per_s(time_now_us() - start), kb_per_s(alone));
    stream_close(stream);
    mem_free(data);
    remove_file("speed");
}

static void test_files_in(const char *where)
{
    folder = where;
    test_ways();
    test_move();
    test_block();
    test_shared();
    test_names();
    test_appending();
    test_sharing_position();
    test_leaks();
    measure();
}

void kernel_main(void)
{
    Stream *stream;

    make_card(&cards[0], 4000, 1); /* 2 MB */
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    CHECK(resolver_add("other", open_other, NULL));
    drivers_start(drivers);
    fs_start();
    test_files_in("/tmp");
    test_full();
    test_wrong_types();
    test_rom();
    test_action();
    put_in(&cards[0]);
    WAIT_SOON(stream_open("/sd/none", OPEN_READ, &stream, 0) == ERROR_FILE_NOT_FOUND &&
              card_next(NULL));
    test_files_in("/sd");
    test_card_gone();
    drivers_stop();
    test_end();
}
