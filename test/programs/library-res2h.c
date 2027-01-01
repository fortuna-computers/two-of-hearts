/* Every function of res2h, each with success and with an error, to see that its arguments reach the kernel in their
 * places: the kernel's own tests are of what the calls do. The first argument is a letter that says which. Returns
 * 0, or the line of the first thing that wasn't as it should, which it also logs. */
#include <stdlib.h>
#include <string.h>

#include "program.h"
#include "res2h/res2h.h"

#define BAD ((void *)8)            /* nothing open has this number, and it isn't an address either */
#define BEYOND (5000000000u)       /* more than 32 bits hold */
#define HIGH (UINT64_C(1) << 33)   /* its low half is 0 */
#define LETTERS "abcdefghijklmnopqrstuvwxyz"
#define SIZE 26

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

/* A new file with this text. */
static Error put(const char *path, const char *text)
{
    Block *b;
    Error e = res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &b);

    if (e != OK)
        return e;
    e = res2h_block_write(b, 0, text, strlen(text), NULL);
    Error closed = res2h_block_close(b);
    return e != OK ? e : closed;
}

/* ---- Streams ---- */

static int streams(void)
{
    const char *path = "/tmp/letters";
    Stream *s = BAD;
    char text[SIZE + 1] = "";
    size_t got = 99;
    uint64_t position = 99;

    NEED(res2h_stream_open("/tmp/nothing", OPEN_READ, &s, 0) == ERROR_FILE_NOT_FOUND && !s);
    NEED(res2h_stream_open(path, OPEN_WRITE | OPEN_NEW, &s, FOREVER) == OK && s);
    NEED(res2h_stream_write(s, LETTERS, 20, &got, 0) == OK && got == 20);
    NEED(res2h_stream_write(s, LETTERS + 20, 6, NULL, FOREVER) == OK);

    NEED(res2h_stream_move(s, -3, FROM_END, &position) == OK && position == SIZE - 3);
    NEED(res2h_stream_read(s, text, sizeof text, &got, 0) == OK && got == 3 && memcmp(text, "xyz", 3) == 0);
    NEED(res2h_stream_read(s, text, sizeof text, &got, 0) == ERROR_STREAM_END);
    NEED(res2h_stream_move(s, 4, FROM_START, NULL) == OK);
    NEED(res2h_stream_move(s, -2, FROM_HERE, &position) == OK && position == 2);
    NEED(res2h_stream_read(s, text, 2, NULL, 0) == OK && memcmp(text, "cdz", 3) == 0);
    NEED(res2h_stream_move(s, BEYOND, FROM_START, &position) == OK && position == BEYOND);
    NEED(res2h_stream_read(s, text, sizeof text, NULL, 0) == ERROR_STREAM_END);
    NEED(res2h_stream_move(s, -(int64_t)BEYOND + 1, FROM_HERE, &position) == OK && position == 1);
    NEED(res2h_stream_move(s, -2, FROM_HERE, &position) == ERROR_BAD_REQUEST);
    NEED(res2h_stream_close(s) == OK && res2h_stream_close(s) == ERROR_BAD_REQUEST);

    NEED(res2h_stream_open(path, OPEN_READ, &s, 0) == OK);
    NEED(res2h_stream_write(s, "x", 1, NULL, 0) == ERROR_FILE_READ_ONLY && res2h_stream_close(s) == OK);
    return 0;
}

/* /shared/messages has messages of at most 64 bytes, and /shared/pipe plain bytes. */
static int messages(void)
{
    static char many[10000];
    Stream *s, *pipe;
    char text[64], sender[SENDER_SIZE] = "#";
    size_t got = 0, read = 0;

    NEED(res2h_stream_open("/shared/messages", OPEN_WRITE, &s, 0) == OK);
    NEED(res2h_stream_read(s, text, sizeof text, NULL, 20) == ERROR_TIME_LIMIT);
    NEED(res2h_stream_read_from(s, text, sizeof text, &got, sender, sizeof sender, 20) == ERROR_TIME_LIMIT);
    NEED(res2h_stream_write(s, "hello", 5, NULL, 0) == OK);
    NEED(res2h_stream_read_from(s, text, sizeof text, &got, sender, SENDER_SIZE - 1, 0) == ERROR_BAD_REQUEST);
    NEED(res2h_stream_read_from(s, text, sizeof text, &got, sender, sizeof sender, FOREVER) == OK);
    NEED(got == 5 && memcmp(text, "hello", 5) == 0 && atoi(sender) == process_own()->number);
    NEED(res2h_stream_write(s, "again", 5, NULL, 0) == OK);
    NEED(res2h_stream_read_from(s, text, sizeof text, NULL, sender, sizeof sender, 0) == OK);

    /* It doesn't fit, and nobody reads. */
    NEED(res2h_stream_open("/shared/pipe", OPEN_READ, &pipe, 0) == OK && res2h_stream_close(s) == OK);
    NEED(res2h_stream_open("/shared/pipe", OPEN_WRITE, &s, 0) == OK);
    NEED(res2h_stream_write(s, many, sizeof many, &got, 20) == ERROR_TIME_LIMIT && got > 0 && got < sizeof many);
    NEED(res2h_stream_read(pipe, many, sizeof many, &read, 0) == OK && read == got);
    NEED(res2h_stream_close(pipe) == OK && res2h_stream_close(s) == OK);
    return 0;
}

/* ---- Blocks ---- */

static int blocks(void)
{
    const char *path = "/tmp/block";
    Block *b = BAD, *other = BAD;
    Stream *s;
    char text[8] = "";
    size_t got = 99;
    uint64_t size = 99;
    void *memory = BAD;

    NEED(res2h_block_open("/tmp/nothing", OPEN_READ, &b) == ERROR_FILE_NOT_FOUND && !b);
    NEED(res2h_block_open(path, OPEN_WRITE | OPEN_NEW, &b) == OK && b);
    NEED(res2h_block_write(b, 0, "abcdef", 6, &got) == OK && got == 6);
    NEED(res2h_block_write(b, AT_END, "gh", 2, NULL) == OK && res2h_block_size(b, &size) == OK && size == 8);
    NEED(res2h_block_read(b, 5, text, sizeof text, &got) == OK && got == 3 && memcmp(text, "fgh", 3) == 0);
    NEED(res2h_block_read(b, 0, text, 1, NULL) == OK && text[0] == 'a');

    /* With only the low half these would be at 0. */
    NEED(res2h_block_read(b, HIGH, text, sizeof text, &got) == OK && got == 0);
    NEED(res2h_block_read(b, BEYOND, text, sizeof text, &got) == OK && got == 0);
    NEED(res2h_block_write(b, HIGH, "x", 1, &got) != OK && got == 0);
    NEED(res2h_block_resize(b, HIGH) != OK);
    NEED(res2h_block_size(b, &size) == OK && size == 8);

    NEED(res2h_block_resize(b, 10) == OK && res2h_block_size(b, &size) == OK && size == 10);
    NEED(res2h_block_map(b, &memory) == OK && memcmp(memory, "abcdefgh\0", 10) == 0);
    ((char *)memory)[1] = 'B';
    NEED(res2h_block_resize(b, 20) == ERROR_BLOCK_MAPPED && res2h_block_close(b) == OK);
    NEED(res2h_block_close(b) == ERROR_BAD_REQUEST && res2h_block_size(b, &size) == ERROR_BAD_REQUEST);
    NEED(res2h_block_map(b, &memory) == ERROR_BAD_REQUEST && !memory);

    NEED(res2h_stream_open(path, OPEN_READ, &s, 0) == OK && res2h_block_from_stream(s, &b) == OK && b);
    NEED(res2h_stream_close(s) == OK && res2h_block_read(b, 1, text, 1, NULL) == OK && text[0] == 'B');
    NEED(res2h_block_write(b, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    NEED(res2h_block_from_stream(s, &other) == ERROR_BAD_REQUEST && !other && res2h_block_close(b) == OK);
    return 0;
}

/* ---- Databases ---- */

static int set_values(Database *db)
{
    NEED(res2h_db_set_bool(db, "yes", true) == OK && res2h_db_set_int(db, "int", -(int64_t)BEYOND) == OK);
    NEED(res2h_db_set_decimal(db, "decimal", 0.1) == OK && res2h_db_set_text(db, "text", "hello") == OK);
    NEED(res2h_db_set_empty(db, "object", DB_OBJECT) == OK && res2h_db_set_empty(db, "list", DB_LIST) == OK);
    NEED(res2h_db_set_empty(db, "text", DB_TEXT) == ERROR_BAD_REQUEST);
    NEED(res2h_db_set_int(db, "object/inside", 7) == OK && res2h_db_set_comment(db, "int", "a number") == OK);

    NEED(res2h_db_set_bool(db, "no/yes", true) == ERROR_NOT_FOUND);
    NEED(res2h_db_set_int(db, "no/int", 1) == ERROR_NOT_FOUND);
    NEED(res2h_db_set_decimal(db, "no/decimal", 1) == ERROR_NOT_FOUND);
    NEED(res2h_db_set_text(db, "no/text", "") == ERROR_NOT_FOUND);
    NEED(res2h_db_set_empty(db, "no/object", DB_OBJECT) == ERROR_NOT_FOUND);
    NEED(res2h_db_set_comment(db, "no", "text") == ERROR_NOT_FOUND);
    NEED(res2h_db_set_null(db, "null") == ERROR_NOT_SUPPORTED); /* TOML has none */
    return 0;
}

static int get_values(Database *db)
{
    DbType type = DB_NULL;
    bool yes = false;
    int64_t number = 0;
    double decimal = 0;
    char text[10] = "#";
    size_t needed = 0;

    NEED(res2h_db_get_type(db, "list", &type) == OK && type == DB_LIST);
    NEED(res2h_db_get_bool(db, "yes", &yes) == OK && yes);
    NEED(res2h_db_get_int(db, "int", &number) == OK && number == -(int64_t)BEYOND);
    NEED(res2h_db_get_decimal(db, "decimal", &decimal) == OK && decimal == 0.1);
    NEED(res2h_db_get_text(db, "text", text, 5, &needed) == ERROR_BAD_REQUEST && needed == 6 && text[0] == '#');
    NEED(res2h_db_get_text(db, "text", text, sizeof text, NULL) == OK && strcmp(text, "hello") == 0);
    NEED(res2h_db_get_comment(db, "int", text, 8, &needed) == ERROR_BAD_REQUEST && needed == 9);
    NEED(res2h_db_get_comment(db, "int", text, sizeof text, NULL) == OK && strcmp(text, "a number") == 0);

    NEED(res2h_db_get_type(db, "no", &type) == ERROR_NOT_FOUND && type == DB_LIST);
    NEED(res2h_db_get_bool(db, "int", &yes) == ERROR_WRONG_TYPE && yes);
    NEED(res2h_db_get_int(db, "text", &number) == ERROR_WRONG_TYPE && number == -(int64_t)BEYOND);
    NEED(res2h_db_get_decimal(db, "text", &decimal) == ERROR_WRONG_TYPE && decimal == 0.1);
    return 0;
}

/* Changes that are forgotten, and values that move, between two databases too. */
static int change_values(Database *db)
{
    Database *other;
    int64_t number = 0;
    DbType type;

    NEED(res2h_db_remove(db, "int") == OK && res2h_db_get_type(db, "int", &type) == ERROR_NOT_FOUND);
    res2h_db_undo(db);
    NEED(res2h_db_get_type(db, "int", &type) == OK && type == DB_INT);
    NEED(res2h_db_remove(db, "no") == ERROR_NOT_FOUND);

    NEED(res2h_db_open("/tmp/other.toml", OPEN_WRITE | OPEN_CREATE, &other, NULL, 0) == OK);
    NEED(res2h_db_set_int(other, "new", 1) == OK && res2h_flush(HANDLE(other), NULL) == OK);
    Error e = res2h_db_move(db, "int", other, "new", false);
    NEED((e == OK ? res2h_flush(HANDLE(db), NULL) : e) == ERROR_FILE_EXISTS);
    res2h_db_undo(db);
    NEED(res2h_db_move(db, "int", other, "new", true) == OK && res2h_flush(HANDLE(db), NULL) == OK);
    NEED(res2h_db_get_type(db, "int", &type) == ERROR_NOT_FOUND);
    NEED(res2h_db_get_int(other, "new", &number) == OK && number == -(int64_t)BEYOND);
    NEED(res2h_db_close(other) == OK);
    return 0;
}

static int databases(void)
{
    const char *path = "/tmp/values.toml";
    Database *db = BAD;
    Stream *s;
    DbType type = DB_INT;
    int line = 0, failed;

    NEED(res2h_db_open("/tmp/nothing", OPEN_READ, &db, NULL, 0) == ERROR_FILE_NOT_FOUND && !db);
    NEED(res2h_db_open(path, OPEN_WRITE | OPEN_NEW, &db, &line, FOREVER) == OK && db);
    if ((failed = set_values(db)))
        return failed;
    NEED(res2h_db_close(db) == OK && res2h_db_close(db) == ERROR_BAD_REQUEST);
    NEED(res2h_db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    if ((failed = get_values(db)) || (failed = change_values(db)))
        return failed;

    /* Its text, with an error in the second line. */
    NEED(res2h_stream_open(path, OPEN_WRITE | OPEN_EMPTY, &s, 0) == OK);
    NEED(res2h_stream_write(s, "a = 1\nb = \n", 11, NULL, 0) == OK);
    NEED(res2h_flush(HANDLE(s), &line) == ERROR_BAD_TEXT && line == 2);
    NEED(res2h_flush(HANDLE(s), NULL) == ERROR_BAD_TEXT);
    res2h_stream_close(s);
    NEED(res2h_db_close(db) == OK && res2h_flush(HANDLE(db), &line) == ERROR_BAD_REQUEST && line == 0);
    NEED(put("/tmp/bad.toml", "a = 1\nb = 2\nc = \n") == OK);
    NEED(res2h_db_open("/tmp/bad.toml", OPEN_READ, &db, &line, 0) == ERROR_BAD_TEXT && line == 3 && !db);
    NEED(res2h_db_open("/tmp/bad.toml", OPEN_READ, &db, NULL, 0) == ERROR_BAD_TEXT);

    NEED(res2h_db_open("/tmp/values.json", OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK);
    NEED(res2h_db_set_null(db, "null") == OK && res2h_db_get_type(db, "null", &type) == OK && type == DB_NULL);
    NEED(res2h_db_close(db) == OK);
    return 0;
}

static int keys(void)
{
    Database *db;
    Keys *all = BAD, *inside = BAD;
    Stream *changes = BAD;
    char name[10], text[10];
    DbValue value = { .text = text, .text_size = sizeof text };
    size_t got = 99;

    NEED(put("/tmp/keys.toml", "x = 5\n[part]\nname = \"value\"\n") == OK);
    NEED(res2h_db_open("/tmp/keys.toml", OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(res2h_db_keys_start(db, "no", &all) == ERROR_NOT_FOUND && !all);
    NEED(res2h_db_keys_start(db, "", &all) == OK);
    NEED(res2h_db_keys_enter(all, &inside) == ERROR_BAD_REQUEST && !inside); /* it gave none yet */
    NEED(res2h_db_keys_next(all, name, sizeof name, &value) == OK && strcmp(name, "x") == 0);
    NEED(value.type == DB_INT && value.integer == 5);
    NEED(res2h_db_keys_next(all, name, 4, &value) == ERROR_BAD_REQUEST && value.text_size == 5);
    value.text_size = sizeof text;
    NEED(res2h_db_keys_next(all, NULL, 0, &value) == OK && value.type == DB_OBJECT);
    NEED(res2h_db_keys_enter(all, &inside) == OK);
    NEED(res2h_db_keys_next(inside, name, sizeof name, &value) == OK && strcmp(name, "name") == 0);
    NEED(value.type == DB_TEXT && strcmp(text, "value") == 0);
    NEED(res2h_db_keys_next(inside, name, sizeof name, &value) == ERROR_KEYS_END);
    res2h_db_keys_end(inside);
    NEED(res2h_db_keys_next(inside, name, sizeof name, &value) == ERROR_BAD_REQUEST);
    res2h_db_keys_end(all);
    NEED(res2h_db_keys_start(db, "part", &all) == OK);
    NEED(res2h_db_keys_next(all, name, sizeof name, &value) == OK && strcmp(name, "name") == 0);
    res2h_db_keys_end(all);

    NEED(res2h_db_subscribe(db, "part//name", &changes) == ERROR_BAD_REQUEST && !changes);
    NEED(res2h_db_subscribe(db, "part", &changes) == OK);
    NEED(res2h_db_set_int(db, "x", 6) == OK && res2h_flush(HANDLE(db), NULL) == OK);
    NEED(res2h_stream_read(changes, text, sizeof text, NULL, 0) == ERROR_TIME_LIMIT);
    NEED(res2h_db_set_int(db, "part/name", 6) == OK && res2h_flush(HANDLE(db), NULL) == OK);
    NEED(res2h_stream_read(changes, text, sizeof text, &got, FOREVER) == OK && got == 0);
    NEED(res2h_stream_close(changes) == OK && res2h_db_close(db) == OK);
    return 0;
}

/* ---- Any of them ---- */

static int info(void)
{
    const char *path = "/tmp/info";
    char text[32] = "#";
    Res2hInfo i = { .path = text, .path_size = sizeof text };
    Stream *s, *messages;
    Block *b;
    Database *folder;

    NEED(put(path, LETTERS) == OK && res2h_stream_open(path, OPEN_READ, &s, 0) == OK);
    NEED(res2h_info(HANDLE(s), &i) == OK && i.type == RES2H_BLOCK && i.size == SIZE);
    NEED(i.path == text && strcmp(text, path) == 0 && i.path_size == strlen(path) + 1);
    i.path_size--;
    text[0] = '#';
    NEED(res2h_info(HANDLE(s), &i) == ERROR_BAD_REQUEST && i.path_size == strlen(path) + 1 && text[0] == '#');
    NEED(i.type == RES2H_BLOCK && i.size == SIZE && i.path == text);
    i = (Res2hInfo){ .path = NULL };
    NEED(res2h_info(HANDLE(s), &i) == OK && !i.path && i.path_size == strlen(path) + 1);
    NEED(res2h_stream_close(s) == OK && res2h_info(HANDLE(s), &i) == ERROR_BAD_REQUEST);

    NEED(res2h_db_open("/tmp", OPEN_READ, &folder, NULL, 0) == OK);
    NEED(res2h_info(HANDLE(folder), &i) == OK && i.type == RES2H_DATABASE && i.path_size == 5);
    NEED(res2h_stream_open("/shared/messages", OPEN_READ, &messages, 0) == OK);
    NEED(res2h_info(HANDLE(messages), &i) == OK && i.type == RES2H_STREAM && i.size == 0);
    NEED(res2h_block_open("/shared/block", OPEN_READ, &b) == OK);
    NEED(res2h_info(HANDLE(b), &i) == OK && i.type == RES2H_BLOCK && i.size == 300);
    NEED(res2h_db_close(folder) == OK && res2h_stream_close(messages) == OK && res2h_block_close(b) == OK);
    return 0;
}

static int waits(void)
{
    Stream *messages, *file;
    Block *b;

    NEED(put("/tmp/wait", "x") == OK && res2h_stream_open("/tmp/wait", OPEN_READ, &file, 0) == OK);
    NEED(res2h_stream_open("/shared/messages", OPEN_WRITE, &messages, 0) == OK);
    Wait two[] = { { HANDLE(messages), WAIT_READ, true }, { HANDLE(file), WAIT_READ, false } };
    NEED(res2h_wait(two, 2, FOREVER) == OK && !two[0].ready && two[1].ready);
    NEED(res2h_wait(two, 1, 20) == ERROR_TIME_LIMIT && !two[0].ready);
    two[0].wanted = WAIT_WRITE;
    NEED(res2h_wait(two, 2, 0) == OK && two[0].ready && two[1].ready);
    NEED(res2h_wait(NULL, 0, 20) == ERROR_TIME_LIMIT);

    NEED(res2h_block_open("/tmp/wait", OPEN_READ, &b) == OK);
    Wait block = { HANDLE(b), WAIT_READ, false };
    NEED(res2h_wait(&block, 1, FOREVER) == ERROR_WRONG_TYPE && !block.ready);
    NEED(res2h_block_close(b) == OK && res2h_stream_close(file) == OK && res2h_stream_close(messages) == OK);
    return 0;
}

static int error_texts(void)
{
    for (int i = OK; i <= ERROR_NO_LIBRARY; i++) {
        const char *text = res2h_error_text((Error)i);

        NEED(text && text[0] && strcmp(text, "unknown error") != 0);
    }
    NEED(strcmp(res2h_error_text(OK), "ok") == 0);
    NEED(strcmp(res2h_error_text(ERROR_NO_ANSWER), "not answering") == 0);
    NEED(strcmp(res2h_error_text((Error)9999), "unknown error") == 0);
    return 0;
}

/* ---- Two programs and one lock, that of /shared/block ---- */

/* Takes it, and ends with it when it gets a byte from /shared/messages. */
static int hold_lock(void)
{
    Block *b;
    Stream *messages;
    bool died = true;
    char byte;

    NEED(res2h_block_open("/shared/block", OPEN_READ, &b) == OK);
    NEED(res2h_stream_open("/shared/messages", OPEN_READ, &messages, 0) == OK);
    NEED(res2h_unlock(HANDLE(b)) == ERROR_BAD_REQUEST);
    NEED(res2h_lock(HANDLE(b), FOREVER, &died) == OK && !died);
    NEED(res2h_lock(HANDLE(b), 0, NULL) == ERROR_BAD_REQUEST); /* it has it already */
    LOG("waiting");
    NEED(res2h_stream_read(messages, &byte, 1, NULL, FOREVER) == OK);
    return 0;
}

static int take_lock(void)
{
    Block *b;
    Stream *messages;
    bool died = false;

    NEED(res2h_block_open("/shared/block", OPEN_READ, &b) == OK);
    NEED(res2h_stream_open("/shared/messages", OPEN_WRITE, &messages, 0) == OK);
    NEED(res2h_lock(HANDLE(b), 20, &died) == ERROR_TIME_LIMIT && !died);
    NEED(res2h_stream_write(messages, "x", 1, NULL, 0) == OK);
    NEED(res2h_lock(HANDLE(b), FOREVER, &died) == OK && died);
    NEED(res2h_unlock(HANDLE(b)) == OK && res2h_unlock(HANDLE(b)) == ERROR_BAD_REQUEST);
    NEED(res2h_lock(HANDLE(b), 0, &died) == OK && !died && res2h_unlock(HANDLE(b)) == OK);
    return 0;
}

/* ---- Given to who runs already, here itself ---- */

static int given(void)
{
    char path[48] = "/proc/", digits[12];
    int at = sizeof digits - 1;
    Stream *s, *taken;
    char byte;

    digits[at] = '\0';
    for (int rest = process_own()->number; rest; rest /= 10)
        digits[--at] = (char)('0' + rest % 10);
    strcat(strcat(path, digits + at), "/shared/given");

    NEED(put("/tmp/given", LETTERS) == OK && res2h_stream_open("/tmp/given", OPEN_READ, &s, 0) == OK);
    NEED(res2h_stream_read(s, &byte, 1, NULL, 0) == OK && byte == 'a');
    NEED(res2h_give(BAD, path) == ERROR_BAD_REQUEST);
    NEED(res2h_give(HANDLE(s), "/tmp/elsewhere") == ERROR_NOT_SUPPORTED);
    NEED(res2h_give(HANDLE(s), path) == OK && res2h_give(HANDLE(s), path) == ERROR_FILE_EXISTS);
    NEED(res2h_stream_close(s) == OK && res2h_stream_open(path, OPEN_READ, &taken, 0) == OK);
    NEED(res2h_stream_read(taken, &byte, 1, NULL, 0) == OK && byte == 'b'); /* the same position */
    NEED(res2h_stream_close(taken) == OK);
    NEED(res2h_stream_open(path, OPEN_READ, &taken, 0) == ERROR_FILE_NOT_FOUND && !taken);
    return 0;
}

/* ---- What the parent gave ---- */

static int give(void)
{
    const char *args[] = { "library-res2h", "c", NULL };
    Stream *s;
    Block *b;
    Database *db;
    int number;

    NEED(put("/tmp/given", LETTERS) == OK && put("/tmp/given.toml", "x = 5\n") == OK);
    NEED(res2h_stream_open("/tmp/given", OPEN_READ, &s, 0) == OK);
    NEED(res2h_block_open("/tmp/given", OPEN_READ, &b) == OK);
    NEED(res2h_db_open("/tmp/given.toml", OPEN_READ, &db, NULL, 0) == OK);
    const InheritedResource given[] = { { "input", HANDLE(s) }, { "all", HANDLE(b) }, { "values", HANDLE(db) } };
    NEED(process_start(&(ProcessDescription){ .path = "/tmp/library-res2h.prog", .args = args, .resources = given,
                                              .resource_count = 3 },
                       &number) == OK);
    return 0;
}

static int get_given(void)
{
    Stream *s = BAD;
    Block *b = BAD;
    Database *db = BAD;
    char byte;
    int64_t x;

    NEED(res2h_get_inherited_stream("output", &s) == ERROR_NOT_FOUND && !s);
    NEED(res2h_get_inherited_stream("all", &s) == ERROR_WRONG_TYPE);
    NEED(res2h_get_inherited_block("values", &b) == ERROR_WRONG_TYPE && !b);
    NEED(res2h_get_inherited_database("input", &db) == ERROR_WRONG_TYPE && !db);

    NEED(res2h_get_inherited_stream("input", &s) == OK && res2h_stream_read(s, &byte, 1, NULL, 0) == OK);
    NEED(byte == 'a' && res2h_stream_close(s) == OK);
    NEED(res2h_get_inherited_block("all", &b) == OK && res2h_block_read(b, 25, &byte, 1, NULL) == OK);
    NEED(byte == 'z' && res2h_block_close(b) == OK);
    NEED(res2h_get_inherited_database("values", &db) == OK && res2h_db_get_int(db, "x", &x) == OK && x == 5);
    NEED(res2h_db_close(db) == OK && res2h_get_inherited_database("values", &db) == ERROR_NOT_FOUND);
    LOG("child done"); /* the test can't see the result of a program that another started */
    return 0;
}

int main(int count, char **args)
{
    if (count < 2)
        return -1;
    switch (args[1][0]) {
    case 's': return streams();
    case 'm': return messages();
    case 'b': return blocks();
    case 'd': return databases();
    case 'k': return keys();
    case 'i': return info();
    case 'w': return waits();
    case 'e': return error_texts();
    case 'h': return hold_lock();
    case 't': return take_lock();
    case 'g': return give();
    case 'c': return get_given();
    case 'v': return given();
    }
    return -1;
}
