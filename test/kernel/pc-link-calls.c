/* The PC's calls for databases, waiting, programs and copies, without a PC: from the bytes of the arguments to
 * those of the results. Those for streams and blocks, and the end of a link: test/pc/pc-link.c */
#include <math.h>

#include "process-tests.h"

#include "calls.h"
#include "block.h"
#include "pc-link/packet.h"
#include "pc-link/resource-calls.h"
#include "pc-link/signatures.h"
#include "pc-link/values.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "stream.h"

#define FILES 1000
#define START_SIZE 8 /* of an answer, before the results */

static Process *module;
static LinkValue results[SIGNATURE_MAX];

static const Signature *signature_of(uint32_t call)
{
    const Signature *s = signatures;

    while (s->call != call)
        s++;
    return s;
}

/* False: nothing was carried out, so there are no results. */
static bool made;

static Error run_call(uint32_t call, const LinkValue *arguments)
{
    static _Alignas(8) uint8_t request[PACKET_DATA_MAX], answer[PACKET_DATA_MAX + 1];
    static _Alignas(8) char memory[2 * PACKET_DATA_MAX];
    const Signature *s = signature_of(call);
    size_t size = values_write(s->arguments, arguments, request, sizeof request - START_SIZE), needed;

    CHECK(size > 0);
    memset(answer, 0x55, sizeof answer); /* what was there before mustn't show */
    Error e = resource_call_run(module, call, request, size, answer + START_SIZE, PACKET_DATA_MAX - START_SIZE,
                                &size);
    CHECK(answer[PACKET_DATA_MAX] == 0x55 && answer[START_SIZE - 1] == 0x55);
    memset(results, 0, sizeof results);
    made = size > 0 || !s->results[0];
    if (size > 0) {
        CHECK(values_check(s->results, answer + START_SIZE, size, &needed) && needed <= sizeof memory);
        values_read(s->results, answer + START_SIZE, size, memory, results);
    }
    return e;
}

/* CALL(CALL_DB_CLOSE, { handle }): the error. */
#define CALL(call, ...) run_call(call, (LinkValue[SIGNATURE_MAX]){ __VA_ARGS__ })

static int64_t open_database(const char *path, unsigned how)
{
    CHECK(CALL(CALL_DB_OPEN, { .text = path }, { how }, { 0 }) == OK && results[0].number);
    CHECK(results[1].number == 0);
    return results[0].number;
}

static void write_file(const char *path, const void *content, size_t size)
{
    Block *block;

    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    CHECK(block_write(block, 0, content, size, NULL) == OK && block_close(block) == OK);
}

static void put_program(const char *path, const char *name)
{
    size_t size;
    void *file = program_file(name, &size);

    write_file(path, file, size);
    mem_free(file);
}

/* ---- Databases ---- */

static Error set(int64_t db, const char *key, DbType type, int64_t number, double decimal, const char *text)
{
    return CALL(CALL_DB_SET, { db }, { .text = key }, { type }, { number }, { .decimal = decimal },
                { .text = text });
}

static Error get(int64_t db, const char *key, DbType type)
{
    return CALL(CALL_DB_GET, { db }, { .text = key }, { type });
}

/* All that isn't of the type is zero. */
static bool got(int64_t number, double decimal, const char *text, int64_t needed)
{
    return results[0].number == number && results[1].decimal == decimal && strcmp(results[2].text, text) == 0 &&
           results[3].number == needed;
}

static Error type_of(int64_t db, const char *key)
{
    return CALL(CALL_DB_GET_TYPE, { db }, { .text = key });
}

static void test_values(void)
{
    static const int64_t numbers[] = { INT64_MIN, INT64_MAX, 0, -1 };

    CHECK(CALL(CALL_DB_OPEN, { .text = "/tmp/none.toml" }, { OPEN_READ }, { 0 }) == ERROR_FILE_NOT_FOUND);
    CHECK(made && results[0].number == 0 && results[1].number == 0);
    int64_t db = open_database("/tmp/a.json", OPEN_WRITE | OPEN_READ | OPEN_CREATE);

    for (int i = 0; i < 4; i++)
        CHECK(set(db, "n", DB_INT, numbers[i], 0, "") == OK && get(db, "n", DB_INT) == OK &&
              got(numbers[i], 0, "", 0));
    CHECK(get(db, "n", DB_TEXT) == ERROR_WRONG_TYPE && got(0, 0, "", 0));
    CHECK(set(db, "b", DB_BOOL, 1, 0, "") == OK && get(db, "b", DB_BOOL) == OK && got(1, 0, "", 0));
    CHECK(set(db, "b", DB_BOOL, 0, 0, "") == OK && get(db, "b", DB_BOOL) == OK && got(0, 0, "", 0));
    CHECK(set(db, "b", DB_BOOL, 2, 0, "") == ERROR_BAD_REQUEST);
    CHECK(set(db, "d", DB_DECIMAL, 0, -1.5, "") == OK && get(db, "d", DB_DECIMAL) == OK && got(0, -1.5, "", 0));
    CHECK(set(db, "t", DB_TEXT, 0, 0, "\xc3\xa9") == OK && get(db, "t", DB_TEXT) == OK &&
          got(0, 0, "\xc3\xa9", 3));
    CHECK(set(db, "t", DB_TEXT, 0, 0, "") == OK && get(db, "t", DB_TEXT) == OK && got(0, 0, "", 1));
    CHECK(set(db, "0", DB_NULL, 0, 0, "") == OK && type_of(db, "0") == OK && results[0].number == DB_NULL);
    CHECK(set(db, "l", DB_LIST, 0, 0, "") == OK && type_of(db, "l") == OK && results[0].number == DB_LIST);
    CHECK(set(db, "o", DB_OBJECT, 0, 0, "") == OK && type_of(db, "o") == OK && results[0].number == DB_OBJECT);
    CHECK(get(db, "o", DB_OBJECT) == ERROR_BAD_REQUEST && made && got(0, 0, "", 0));
    CHECK(set(db, "o", (DbType)9, 0, 0, "") == ERROR_BAD_REQUEST);
    CHECK(get(db, "none", DB_INT) == ERROR_NOT_FOUND && got(0, 0, "", 0));
    CHECK(type_of(db, "none") == ERROR_NOT_FOUND && results[0].number == 0);

    /* Numbers that don't fit their type: the call isn't made. */
    CHECK(CALL(CALL_DB_GET, { db }, { .text = "n" }, { -1 }) == ERROR_BAD_REQUEST && !made);
    CHECK(CALL(CALL_DB_MOVE, { db }, { .text = "n" }, { db }, { .text = "m" }, { 2 }) == ERROR_BAD_REQUEST);
    CHECK(CALL(CALL_DB_MOVE, { db }, { .text = "n" }, { db }, { .text = "m" }, { 0 }) == OK);
    CHECK(CALL(CALL_DB_MOVE, { db }, { .text = "m" }, { db }, { .text = "b" }, { 0 }) == ERROR_FILE_EXISTS);
    CHECK(CALL(CALL_DB_MOVE, { db }, { .text = "m" }, { db }, { .text = "b" }, { 1 }) == OK);
    CHECK(get(db, "b", DB_INT) == OK && got(-1, 0, "", 0));

    CHECK(CALL(CALL_RES_FLUSH, { db }) == OK && results[0].number == 0);
    CHECK(CALL(CALL_DB_REMOVE, { db }, { .text = "b" }) == OK && type_of(db, "b") == ERROR_NOT_FOUND);
    CHECK(CALL(CALL_DB_REMOVE, { db }, { .text = "b" }) == ERROR_NOT_FOUND);
    CHECK(CALL(CALL_DB_UNDO, { db }) == OK && type_of(db, "b") == OK);
    CHECK(CALL(CALL_DB_CLOSE, { db }) == OK && CALL(CALL_DB_CLOSE, { db }) == ERROR_BAD_REQUEST);
    CHECK(get(db, "b", DB_INT) == ERROR_BAD_REQUEST && CALL(CALL_DB_UNDO, { db }) == ERROR_BAD_REQUEST);

    write_file("/tmp/bad.toml", "a = 1\nb =\n", 10);
    CHECK(CALL(CALL_DB_OPEN, { .text = "/tmp/bad.toml" }, { OPEN_READ }, { 0 }) == ERROR_BAD_TEXT);
    CHECK(results[0].number == 0 && results[1].number == 2);
}

/* TOML has these, and comments. */
static void test_toml(void)
{
    int64_t db = open_database("/tmp/a.toml", OPEN_WRITE | OPEN_READ | OPEN_CREATE);

    CHECK(set(db, "d", DB_DECIMAL, 0, NAN, "") == OK && get(db, "d", DB_DECIMAL) == OK);
    CHECK(isnan(results[1].decimal));
    CHECK(set(db, "d", DB_DECIMAL, 0, -INFINITY, "") == OK && get(db, "d", DB_DECIMAL) == OK &&
          got(0, -INFINITY, "", 0));
    CHECK(CALL(CALL_DB_GET_COMMENT, { db }, { .text = "d" }) == OK && results[0].text[0] == '\0');
    CHECK(CALL(CALL_DB_SET_COMMENT, { db }, { .text = "d" }, { 1 }, { .text = "low" }) == OK);
    CHECK(CALL(CALL_DB_GET_COMMENT, { db }, { .text = "d" }) == OK && strcmp(results[0].text, "low") == 0 &&
          results[1].number == 4);
    CHECK(CALL(CALL_DB_SET_COMMENT, { db }, { .text = "d" }, { 0 }, { .text = "ignored" }) == OK);
    CHECK(CALL(CALL_DB_GET_COMMENT, { db }, { .text = "d" }) == OK && strcmp(results[0].text, "") == 0);
    CHECK(CALL(CALL_DB_GET_COMMENT, { db }, { .text = "x" }) == ERROR_NOT_FOUND && results[1].number == 0);
    CHECK(CALL(CALL_DB_CLOSE, { db }) == OK);
}

/* ---- Listings, and what fits in an answer ---- */

static Error next(int64_t keys)
{
    return CALL(CALL_DB_KEYS_NEXT, { keys });
}

static bool is_next(const char *name, DbType type, int64_t number, double decimal, const char *text,
                    int64_t needed)
{
    return strcmp(results[0].text, name) == 0 && results[1].number == type && results[2].number == number &&
           results[3].decimal == decimal && strcmp(results[4].text, text) == 0 && results[5].number == needed;
}

static int64_t start_keys(int64_t db, const char *inside)
{
    CHECK(CALL(CALL_DB_KEYS_START, { db }, { .text = inside }) == OK && results[0].number);
    return results[0].number;
}

static void test_keys(void)
{
    static const char content[] = "{\"n\": -7, \"b\": true, \"d\": 2.5, \"t\": \"four\", \"0\": null,"
                                  " \"o\": {\"in\": 1}, \"l\": [\"x\"]}";

    write_file("/tmp/k.json", content, sizeof content - 1);
    int64_t db = open_database("/tmp/k.json", OPEN_READ), keys = start_keys(db, ""), second = start_keys(db, "l");

    CHECK(CALL(CALL_DB_KEYS_ENTER, { keys }) == ERROR_BAD_REQUEST && results[0].number == 0);
    CHECK(next(keys) == OK && is_next("n", DB_INT, -7, 0, "", 0));
    CHECK(next(second) == OK && is_next("0", DB_TEXT, 0, 0, "x", 2)); /* each has its own place */
    CHECK(next(keys) == OK && is_next("b", DB_BOOL, 1, 0, "", 0));
    CHECK(CALL(CALL_DB_KEYS_ENTER, { keys }) == ERROR_WRONG_TYPE);
    CHECK(next(keys) == OK && is_next("d", DB_DECIMAL, 0, 2.5, "", 0));
    CHECK(next(keys) == OK && is_next("t", DB_TEXT, 0, 0, "four", 5));
    CHECK(next(keys) == OK && is_next("0", DB_NULL, 0, 0, "", 0));
    CHECK(next(keys) == OK && is_next("o", DB_OBJECT, 0, 0, "", 0));
    CHECK(next(second) == ERROR_KEYS_END && is_next("", DB_NULL, 0, 0, "", 0));
    CHECK(CALL(CALL_DB_KEYS_ENTER, { keys }) == OK && results[0].number);
    int64_t inside = results[0].number;
    CHECK(next(inside) == OK && is_next("in", DB_INT, 1, 0, "", 0) && next(inside) == ERROR_KEYS_END);
    CHECK(next(keys) == OK && is_next("l", DB_LIST, 0, 0, "", 0) && next(keys) == ERROR_KEYS_END);
    CHECK(next(db) == ERROR_BAD_REQUEST && is_next("", DB_NULL, 0, 0, "", 0)); /* another type */
    CHECK(CALL(CALL_DB_KEYS_START, { db }, { .text = "n" }) == ERROR_WRONG_TYPE && results[0].number == 0);

    CHECK(CALL(CALL_DB_KEYS_END, { inside }) == OK && CALL(CALL_DB_KEYS_END, { second }) == OK);
    CHECK(CALL(CALL_DB_CLOSE, { keys }) == ERROR_BAD_REQUEST);
    CHECK(CALL(CALL_DB_KEYS_END, { keys }) == OK && next(keys) == ERROR_BAD_REQUEST);
    CHECK(CALL(CALL_DB_CLOSE, { db }) == OK);
}

static char *repeat(char letter, size_t count)
{
    static char texts[2][5000];
    static int last;

    last = !last;
    memset(texts[last], letter, count);
    texts[last][count] = '\0';
    return texts[last];
}

/* A database with this name and text alone, listed. */
static Error list_one(size_t name, size_t text)
{
    Database *here;

    CHECK(db_open("/tmp/one.json", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &here, NULL, 0) == OK);
    CHECK(db_set_text(here, repeat('k', name), repeat('v', text)) == OK && db_close(here) == OK);
    int64_t db = open_database("/tmp/one.json", OPEN_READ), keys = start_keys(db, "");
    Error e = next(keys);

    if (e == OK)
        CHECK(is_next(repeat('k', name), DB_TEXT, 0, 0, repeat('v', text), (int64_t)text + 1));
    else
        CHECK(results[0].text[0] == '\0' && results[4].text[0] == '\0');
    LinkValue kept[SIGNATURE_MAX];
    memcpy(kept, results, sizeof kept);
    CHECK(CALL(CALL_DB_KEYS_END, { keys }) == OK && CALL(CALL_DB_CLOSE, { db }) == OK);
    memcpy(results, kept, sizeof kept);
    return e;
}

static void test_sizes(void)
{
    int64_t db = open_database("/tmp/long.toml", OPEN_WRITE | OPEN_READ | OPEN_CREATE);

    CHECK(set(db, "t", DB_TEXT, 0, 0, repeat('x', PC_TEXT_MAX)) == OK && get(db, "t", DB_TEXT) == OK &&
          got(0, 0, repeat('x', PC_TEXT_MAX), PC_TEXT_MAX + 1));
    CHECK(set(db, "t", DB_TEXT, 0, 0, repeat('x', PC_TEXT_MAX + 1)) == OK);
    CHECK(get(db, "t", DB_TEXT) == ERROR_BAD_REQUEST && got(0, 0, "", PC_TEXT_MAX + 2));
    CHECK(CALL(CALL_DB_SET_COMMENT, { db }, { .text = "t" }, { 1 }, { .text = repeat('c', PC_TEXT_MAX) }) == OK);
    CHECK(CALL(CALL_DB_GET_COMMENT, { db }, { .text = "t" }) == OK &&
          strcmp(results[0].text, repeat('c', PC_TEXT_MAX)) == 0);
    CHECK(CALL(CALL_DB_SET_COMMENT, { db }, { .text = "t" }, { 1 }, { .text = repeat('c', PC_TEXT_MAX + 1) }) ==
          OK);
    CHECK(CALL(CALL_DB_GET_COMMENT, { db }, { .text = "t" }) == ERROR_BAD_REQUEST);
    CHECK(results[0].text[0] == '\0' && results[1].number == PC_TEXT_MAX + 2);
    CHECK(CALL(CALL_DB_UNDO, { db }) == OK && CALL(CALL_DB_CLOSE, { db }) == OK);

    /* The answer has 4,176 bytes for the two; either can have its most. */
    CHECK(list_one(255, PC_TEXT_MAX) == OK);
    CHECK(list_one(376, PC_TEXT_MAX) == OK);
    CHECK(list_one(1, PC_TEXT_MAX) == OK);
    CHECK(list_one(NAME_SIZE - 1, 3411) == OK && list_one(NAME_SIZE - 1, 0) == OK);
    CHECK(list_one(1, PC_TEXT_MAX + 1) == ERROR_BAD_REQUEST);
    CHECK(results[1].number == DB_TEXT && results[5].number == PC_TEXT_MAX + 2);
    CHECK(list_one(377, PC_TEXT_MAX) == ERROR_BAD_REQUEST);
    CHECK(results[1].number == DB_TEXT && results[5].number == PC_TEXT_MAX + 1);
    CHECK(list_one(NAME_SIZE - 1, 3412) == ERROR_BAD_REQUEST && results[5].number == 3413);
    CHECK(list_one(NAME_SIZE, 1) == ERROR_BAD_REQUEST);
    CHECK(results[1].number == DB_NULL && results[5].number == NAME_SIZE + 1);
    CHECK(list_one(3411, 1) == ERROR_BAD_REQUEST && results[5].number == 3412); /* as the room for a text */
}

static void test_many_files(void)
{
    static uint8_t seen[FILES];
    char path[40];
    int count = 0;

    CHECK(CALL(CALL_DB_OPEN, { .text = "/tmp" }, { OPEN_WRITE }, { 0 }) == OK);
    int64_t tmp = results[0].number;
    CHECK(set(tmp, "many", DB_OBJECT, 0, 0, "") == OK && set(tmp, "many/type", DB_TEXT, 0, 0, "folder") == OK);
    CHECK(CALL(CALL_DB_CLOSE, { tmp }) == OK);
    for (int i = 0; i < FILES; i++) {
        snprintf(path, sizeof path, "/tmp/many/file %d", i);
        write_file(path, "x", 1);
    }
    int64_t db = open_database("/tmp/many", OPEN_READ), keys = start_keys(db, "");
    while (next(keys) == OK) {
        int number = -1;

        CHECK(sscanf(results[0].text, "file %d", &number) == 1 && number >= 0 && number < FILES);
        CHECK(results[1].number == DB_OBJECT && !seen[number]++);
        count++;
    }
    CHECK(count == FILES && next(keys) == ERROR_KEYS_END);
    CHECK(CALL(CALL_DB_KEYS_END, { keys }) == OK && CALL(CALL_DB_CLOSE, { db }) == OK);
}

/* ---- Waiting ---- */

#define NONE { .texts = { NULL, 0 } } /* {0} would leave the count of a union as it was */
#define NUMBERS(...) { .numbers = { (int64_t[]){ __VA_ARGS__ }, sizeof(int64_t[]){ __VA_ARGS__ } / 8 } }

static bool ready_are(int64_t a, int64_t b, int64_t c)
{
    return results[0].numbers.count == 3 && results[0].numbers.at[0] == a && results[0].numbers.at[1] == b &&
           results[0].numbers.at[2] == c;
}

static void test_waits(void)
{
    static const int64_t many[WAIT_MOST + 1];
    int64_t db = open_database("/tmp/w.toml", OPEN_WRITE | OPEN_READ | OPEN_CREATE), changes[2];

    for (int i = 0; i < 2; i++) {
        CHECK(CALL(CALL_DB_SUBSCRIBE, { db }, { .text = i ? "b" : "a" }) == OK);
        changes[i] = results[0].number;
    }
    CHECK(CALL(CALL_STREAM_OPEN, { .text = "/tmp/w" }, { OPEN_WRITE | OPEN_CREATE }, { 0 }) == OK);
    int64_t file = results[0].number;
    LinkValue two = NUMBERS(changes[0], changes[1]), read_two = NUMBERS(WAIT_READ, WAIT_READ);
    LinkValue all = NUMBERS(changes[0], changes[1], file), wanted = NUMBERS(WAIT_READ, WAIT_READ, WAIT_WRITE);

    CHECK(CALL(CALL_RES_WAIT, two, read_two, { 1 }) == ERROR_TIME_LIMIT);
    CHECK(results[0].numbers.count == 2 && !results[0].numbers.at[0] && !results[0].numbers.at[1]);
    CHECK(CALL(CALL_RES_WAIT, all, wanted, { 0 }) == OK && ready_are(0, 0, 1));
    CHECK(set(db, "b", DB_INT, 1, 0, "") == OK && CALL(CALL_RES_FLUSH, { db }) == OK);
    CHECK(CALL(CALL_RES_WAIT, all, wanted, { FOREVER }) == OK && ready_are(0, 1, 1));

    CHECK(CALL(CALL_RES_WAIT, NONE, NONE, { 1 }) == ERROR_TIME_LIMIT && made && !results[0].numbers.count);
    CHECK(CALL(CALL_RES_WAIT, two, wanted, { 0 }) == ERROR_BAD_REQUEST && !results[0].numbers.count);
    LinkValue wrong = NUMBERS(WAIT_READ, 1ll << 32);
    CHECK(CALL(CALL_RES_WAIT, two, wrong, { 0 }) == ERROR_BAD_REQUEST);
    LinkValue closed = NUMBERS(changes[0], 0);
    CHECK(CALL(CALL_RES_WAIT, closed, read_two, { 0 }) == ERROR_BAD_REQUEST);
    LinkValue too_many = { .numbers = { many, WAIT_MOST + 1 } };
    CHECK(CALL(CALL_RES_WAIT, too_many, too_many, { 0 }) == ERROR_BAD_REQUEST);

    CHECK(CALL(CALL_STREAM_CLOSE, { file }) == OK && CALL(CALL_DB_CLOSE, { db }) == OK);
    CHECK(CALL(CALL_STREAM_CLOSE, { changes[0] }) == OK && CALL(CALL_STREAM_CLOSE, { changes[1] }) == OK);
    CHECK(CALL(CALL_RES_FLUSH, { file }) == ERROR_BAD_REQUEST);
}

/* ---- Programs ---- */

#define TEXTS(...) \
    { .texts = { (const char *const[]){ __VA_ARGS__ }, sizeof(const char *const[]){ __VA_ARGS__ } / sizeof(char *) } }

static int64_t signals; /* of the module */

/* Its end is told as "ended 12 0". */
static bool ends_with(int64_t number, const char *how)
{
    char message[40];

    snprintf(message, sizeof message, "ended %d %s", (int)number, how);
    return CALL(CALL_STREAM_READ, { signals }, { 100 }, { SOON_US / 1000 }) == OK &&
           results[0].data.size == strlen(message) &&
           memcmp(results[0].data.at, message, strlen(message)) == 0;
}

static int sum(const char *text)
{
    int total = 0;

    for (; *text; text++)
        total += (unsigned char)*text;
    return total;
}

static void test_programs(void)
{
    char path[40], how[12];
    LinkValue args = TEXTS("start-memory", "two \xc3\xa9", ""), env = TEXTS("A=1", "B=");

    snprintf(path, sizeof path, "/proc/%d/signals", process_number(module));
    CHECK(CALL(CALL_STREAM_OPEN, { .text = path }, { OPEN_READ }, { 0 }) == OK);
    signals = results[0].number;

    /* It returns the sum of all that it got. */
    CHECK(CALL(CALL_PROCESS_START, { .text = "/tmp/memory.prog" }, args, env, { .text = "/tmp" }, NONE, NONE,
               { 0 }) == OK && results[0].number > 0);
    int64_t number = results[0].number;
    snprintf(how, sizeof how, "%d", (int)number + 3 + sum("start-memory") + sum("two \xc3\xa9") + sum("A=1") +
                                        sum("B=") + sum("/tmp"));
    CHECK(ends_with(number, how));

    /* Without env, and "" is the folder "/". */
    LinkValue name = TEXTS("m");
    CHECK(CALL(CALL_PROCESS_START, { .text = "/tmp/memory.prog" }, name, NONE, { 0 }, NONE, NONE, { 1 }) == OK);
    number = results[0].number;
    snprintf(how, sizeof how, "%d", (int)number + 1 + sum("m") + sum("/"));
    CHECK(ends_with(number, how));

    /* A stream that it inherits. */
    CHECK(CALL(CALL_STREAM_OPEN, { .text = "/tmp/out" }, { OPEN_WRITE | OPEN_CREATE }, { 0 }) == OK);
    int64_t output = results[0].number;
    LinkValue writes = TEXTS("inherit", "w", "output", "hello"), labels = TEXTS("output"),
              handles = NUMBERS(output);
    CHECK(CALL(CALL_PROCESS_START, { .text = "/tmp/inherit.prog" }, writes, NONE, { 0 }, labels, handles,
               { 1 }) == OK);
    CHECK(ends_with(results[0].number, "0"));
    CHECK(CALL(CALL_STREAM_CLOSE, { output }) == OK);
    CHECK(CALL(CALL_STREAM_OPEN, { .text = "/tmp/out" }, { OPEN_READ }, { 0 }) == OK);
    int64_t file = results[0].number;
    CHECK(CALL(CALL_STREAM_READ, { file }, { 100 }, { 0 }) == OK && results[0].data.size == 5 &&
          memcmp(results[0].data.at, "hello", 5) == 0);
    CHECK(CALL(CALL_STREAM_CLOSE, { file }) == OK);

    LinkValue program = { .text = "/tmp/inherit.prog" }, two = NUMBERS(signals, signals);
    CHECK(CALL(CALL_PROCESS_START, program, NONE, NONE, { 0 }, NONE, NONE, { 0 }) == ERROR_BAD_REQUEST);
    CHECK(made && results[0].number == 0);
    CHECK(CALL(CALL_PROCESS_START, program, writes, NONE, { 0 }, labels, two, { 0 }) == ERROR_BAD_REQUEST);
    CHECK(CALL(CALL_PROCESS_START, program, writes, NONE, { 0 }, labels, handles, { 0 }) == ERROR_BAD_REQUEST);
    CHECK(CALL(CALL_PROCESS_START, { .text = "/tmp/none" }, name, NONE, { 0 }, NONE, NONE, { 0 }) ==
          ERROR_FILE_NOT_FOUND && results[0].number == 0);
    CHECK(CALL(CALL_PROCESS_START, { .text = "/tmp/out" }, name, NONE, { 0 }, NONE, NONE, { 0 }) ==
          ERROR_NOT_A_PROGRAM);
    CHECK(CALL(CALL_STREAM_CLOSE, { signals }) == OK);
    wait_programs(1);
}

/* ---- Copies ---- */

static void test_copies(void)
{
    static const LinkValue out = { .text = "/tmp/out" }, a = { .text = "/tmp/copy a" },
                           b = { .text = "/tmp/copy b" };

    CHECK(CALL(CALL_FILE_COPY, out, a, { 0 }) == OK && CALL(CALL_FILE_COPY, out, a, { 0 }) == ERROR_FILE_EXISTS);
    CHECK(CALL(CALL_FILE_COPY, out, a, { 1 }) == OK && CALL(CALL_FILE_MOVE, a, b, { 0 }) == OK);
    CHECK(CALL(CALL_FILE_MOVE, a, b, { 0 }) == ERROR_FILE_NOT_FOUND);
    CHECK(CALL(CALL_BLOCK_OPEN, b, { OPEN_READ }) == OK);
    int64_t block = results[0].number;
    CHECK(CALL(CALL_BLOCK_READ, { block }, { 0 }, { 100 }) == OK && results[0].data.size == 5 &&
          memcmp(results[0].data.at, "hello", 5) == 0);
    CHECK(CALL(CALL_BLOCK_CLOSE, { block }) == OK);
    CHECK(CALL(CALL_FILE_COPY, out, a, { -1 }) == ERROR_BAD_REQUEST && open_error(a.text, OPEN_READ) ==
          ERROR_FILE_NOT_FOUND);
}

/* The link ended between the start of the call and that of its copy: only this can find that out. */
static void test_copy_too_late(void)
{
    HandleUse use;

    process_call_begin(module, &use);
    process_stop_calls(module);
    CHECK(CALL(CALL_FILE_COPY, { .text = "/tmp/out" }, { .text = "/tmp/late" }, { 0 }) == ERROR_CANCELLED);
    process_call_end(&use);
    CHECK(open_error("/tmp/late", OPEN_READ) == ERROR_FILE_NOT_FOUND);
}

void kernel_main(void)
{
    int number;

    processes_init();
    mem_free(program_file("answer", &(size_t){ 0 })); /* on the board it registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    ramdisk_init();
    process_folder_init();
    processes_start_thread();
    put_program("/tmp/memory.prog", "start-memory");
    put_program("/tmp/inherit.prog", "inherit");
    CHECK(process_add_module("module", &number) == OK);
    module = process_use(number);
    if (!module)
        test_end();
    CHECK(process_number(module) == number);

    test_values();
    test_toml();
    test_keys();
    test_sizes();
    test_many_files();
    test_waits();
    test_programs();
    test_copies();
    test_copy_too_late();
    process_leave(module);
    test_end();
}
