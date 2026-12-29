/* Uses databases, at the path of its third argument, in the way that the letter of the second one says.
 * Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#define BAD ((void *)8)
#define MANY 100
#define LEVELS 31 /* of lists: as deep as a database can be */
#define KEY_SIZE 4096 /* the longest key, with its zero */

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static bool same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* By its bits, since NaN isn't equal to itself, and the board has no instructions for a double. */
static uint64_t bits_of(double decimal)
{
    return ((union { double decimal; uint64_t bits; }){ .decimal = decimal }).bits;
}

static double decimal_of(uint64_t bits)
{
    return ((union { uint64_t bits; double decimal; }){ .bits = bits }).decimal;
}

#define NOT_A_NUMBER 0x7ff8000000000000u

/* format: j, a JSON file; t, a TOML file; m, a module. */
static int values(const char *path, char format)
{
    Database *db;
    DbType type = DB_LIST;
    bool boolean = false;
    int64_t integer = 5;
    double decimal = 0;
    char text[6];
    size_t needed = 77;

    NEED(db_open(path, OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK && db);
    NEED(db_get_int(db, "none", &integer) == ERROR_NOT_FOUND && integer == 5);
    NEED(db_get_type(db, "none", &type) == ERROR_NOT_FOUND && type == DB_LIST);
    NEED(db_get_text(db, "none", text, sizeof text, &needed) == ERROR_NOT_FOUND && needed == 77);

    NEED(db_set_bool(db, "yes", true) == OK && db_set_bool(db, "no", false) == OK);
    NEED(db_get_bool(db, "yes", &boolean) == OK && boolean);
    NEED(db_get_bool(db, "no", &boolean) == OK && !boolean);

    NEED(db_set_int(db, "least", INT64_MIN) == OK && db_set_int(db, "most", INT64_MAX) == OK);
    NEED(db_get_int(db, "least", &integer) == OK && integer == INT64_MIN);
    NEED(db_get_int(db, "most", &integer) == OK && integer == INT64_MAX);
    NEED(db_get_bool(db, "most", &boolean) == ERROR_WRONG_TYPE && !boolean);

    NEED(db_set_decimal(db, "half", 0.5) == OK && db_set_int(db, "two", 2) == OK);
    NEED(db_get_decimal(db, "half", &decimal) == OK && bits_of(decimal) == bits_of(0.5));
    NEED(db_get_decimal(db, "two", &decimal) == OK && bits_of(decimal) == bits_of(2.0));
    NEED(db_get_int(db, "half", &integer) == ERROR_WRONG_TYPE && integer == INT64_MAX);
    Error e = db_set_decimal(db, "nan", decimal_of(NOT_A_NUMBER));
    NEED(e == (format == 't' ? OK : ERROR_BAD_REQUEST));
    if (e == OK)
        NEED(db_get_decimal(db, "nan", &decimal) == OK &&
             (bits_of(decimal) & NOT_A_NUMBER) == NOT_A_NUMBER);

    /* One that just fits, and one that just doesn't. */
    NEED(db_set_text(db, "text", "12345") == OK && db_set_text(db, "long", "123456") == OK);
    NEED(db_get_text(db, "text", text, sizeof text, &needed) == OK && needed == 6 && same(text, "12345"));
    NEED(db_get_text(db, "long", text, sizeof text, &needed) == ERROR_BAD_REQUEST && needed == 7);
    NEED(same(text, "12345"));
    NEED(db_get_text(db, "long", NULL, 0, &needed) == ERROR_BAD_REQUEST && needed == 7);
    NEED(db_get_text(db, "text", text, sizeof text, NULL) == OK);
    NEED(db_get_text(db, "two", text, sizeof text, &needed) == ERROR_WRONG_TYPE && needed == 7);
    NEED(db_set_text(db, "text", "\xff") == ERROR_BAD_REQUEST); /* not UTF-8 */

    NEED(db_set_null(db, "null") == (format == 'j' ? OK : ERROR_NOT_SUPPORTED));
    NEED(format != 'j' || (db_get_type(db, "null", &type) == OK && type == DB_NULL));
    NEED(db_set_empty(db, "list", DB_LIST) == OK && db_set_empty(db, "object", DB_OBJECT) == OK);
    NEED(db_set_empty(db, "bad", DB_INT) == ERROR_BAD_REQUEST);
    NEED(kernel_call(CALL_DB_SET, (long)db, (long)"bad", 7, (long)&integer, 0, 0) == ERROR_BAD_REQUEST);
    NEED(kernel_call(CALL_DB_GET, (long)db, (long)"two", DB_NULL, (long)&integer, 0, 0) == ERROR_BAD_REQUEST);
    NEED(kernel_call(CALL_DB_GET, (long)db, (long)"list", DB_LIST, (long)&integer, 0, 0) == ERROR_BAD_REQUEST);
    NEED(db_set_int(db, "list/-", 1) == OK && db_set_text(db, "object/name", "x") == OK);
    NEED(db_set_int(db, "none/x", 1) == ERROR_NOT_FOUND);
    NEED(db_get_type(db, "list", &type) == OK && type == DB_LIST);
    NEED(db_get_type(db, "object/name", &type) == OK && type == DB_TEXT);
    NEED(db_get_type(db, "", &type) == OK && type == DB_OBJECT);

    NEED(db_set_comment(db, "two", "why") == (format == 'j' ? ERROR_NOT_SUPPORTED : OK));
    NEED(db_get_comment(db, "two", text, sizeof text, &needed) == OK);
    NEED(same(text, format == 'j' ? "" : "why") && needed == (format == 'j' ? 1 : 4));
    if (format != 'j') {
        NEED(db_get_comment(db, "two", text, 3, &needed) == ERROR_BAD_REQUEST && needed == 4);
        NEED(db_set_comment(db, "two", NULL) == OK);
        NEED(db_get_comment(db, "two", text, sizeof text, &needed) == OK && needed == 1);
    }

    NEED(db_remove(db, "long") == OK && db_remove(db, "long") == ERROR_NOT_FOUND);
    NEED(db_move(db, "two", db, "pair", false) == OK);
    NEED(db_move(db, "half", db, "pair", false) == ERROR_FILE_EXISTS);
    NEED(db_move(db, "half", db, "pair", true) == OK);
    NEED(db_get_type(db, "pair", &type) == OK && type == DB_DECIMAL);
    NEED(db_get_type(db, "two", &type) == ERROR_NOT_FOUND);
    NEED(db_close(db) == OK && db_close(db) == ERROR_BAD_REQUEST);

    /* Saved; and what is undone isn't. */
    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_get_int(db, "least", &integer) == OK && integer == INT64_MIN);
    NEED(db_set_int(db, "least", 1) == OK);
    db_undo(db);
    NEED(db_get_int(db, "least", &integer) == OK && integer == INT64_MIN);
    NEED(db_close(db) == OK && db_open(path, OPEN_READ, &db, NULL, FOREVER) == OK);
    NEED(db_set_int(db, "least", 1) == ERROR_FILE_READ_ONLY);
    return 0; /* left open */
}

/* Opening what can't be, and a file that isn't valid. */
static int opening(const char *path)
{
    Database *db = BAD;
    Stream *s;
    int line = 9;

    NEED(db_open("/tmp/none.toml", OPEN_READ, &db, &line, 0) == ERROR_FILE_NOT_FOUND && !db && line == 0);
    db = BAD;
    NEED(db_open("none", OPEN_READ, &db, NULL, 0) == ERROR_FILE_BAD_NAME && !db);
    NEED(db_open(path, OPEN_WRITE | OPEN_END, &db, NULL, 0) == ERROR_BAD_REQUEST && !db);
    NEED(stream_open(path, OPEN_WRITE | OPEN_CREATE, &s, 0) == OK);
    NEED(stream_write(s, "a = 1\n= 2\n", 10, NULL, 0) == OK && stream_close(s) == OK);
    db = BAD;
    NEED(db_open(path, OPEN_READ, &db, &line, 0) == ERROR_BAD_TEXT && !db && line == 2);
    NEED(db_open(path, OPEN_WRITE | OPEN_EMPTY, &db, &line, 0) == OK && line == 0);
    NEED(db_set_int(db, "a", 3) == OK && db_close(db) == OK);
    return 0;
}

/* A key of `length` letters. */
static char *key_of(size_t length)
{
    static char key[KEY_SIZE + 100];

    for (size_t i = 0; i < length; i++)
        key[i] = 'k';
    key[length] = '\0';
    return key;
}

static int long_keys(const char *path)
{
    Database *db;
    Keys *keys;
    Stream *changes;
    int64_t integer = 0;
    DbType type;
    static char name[KEY_SIZE];
    DbValue value = { 0 };

    NEED(db_open(path, OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK);
    NEED(db_set_int(db, key_of(KEY_SIZE - 1), 7) == OK);
    NEED(db_get_int(db, key_of(KEY_SIZE - 1), &integer) == OK && integer == 7);
    NEED(db_keys_start(db, "", &keys) == OK);
    NEED(db_keys_next(keys, name, sizeof name - 1, &value) == ERROR_BAD_REQUEST);
    NEED(value.text_size == KEY_SIZE && value.type == DB_NULL);
    value.text_size = 0;
    NEED(db_keys_next(keys, name, sizeof name, &value) == OK && same(name, key_of(KEY_SIZE - 1)));
    db_keys_end(keys);

    const char *key = key_of(KEY_SIZE);
    NEED(db_get_int(db, key, &integer) == ERROR_BAD_REQUEST);
    NEED(db_get_type(db, key, &type) == ERROR_BAD_REQUEST);
    NEED(db_get_text(db, key, name, 5, NULL) == ERROR_BAD_REQUEST);
    NEED(db_get_comment(db, key, name, 5, NULL) == ERROR_BAD_REQUEST);
    NEED(db_set_int(db, key, 1) == ERROR_BAD_REQUEST && db_set_text(db, key, "x") == ERROR_BAD_REQUEST);
    NEED(db_set_comment(db, key, "x") == ERROR_BAD_REQUEST && db_remove(db, key) == ERROR_BAD_REQUEST);
    NEED(db_move(db, key, db, "a", false) == ERROR_BAD_REQUEST);
    NEED(db_move(db, "a", db, key, false) == ERROR_BAD_REQUEST);
    NEED(db_keys_start(db, key, &keys) == ERROR_BAD_REQUEST && !keys);
    NEED(db_subscribe(db, key, &changes) == ERROR_BAD_REQUEST && !changes);
    db_undo(db);
    return 0;
}

/* Texts: the largest that a call takes, and one byte more. */
static int long_text(const char *path)
{
    static char text[1024 * 1024 + 1];
    Database *db;
    size_t needed;

    NEED(db_open(path, OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK);
    for (size_t i = 0; i < sizeof text - 1; i++)
        text[i] = 'x';
    NEED(db_set_text(db, "text", text) == ERROR_BAD_REQUEST);
    NEED(db_set_comment(db, "text", text) == ERROR_BAD_REQUEST);
    text[sizeof text - 2] = '\0';
    NEED(db_set_text(db, "text", text) == OK);
    NEED(db_get_text(db, "text", text, sizeof text - 2, &needed) == ERROR_BAD_REQUEST);
    NEED(needed == sizeof text - 1);
    NEED(db_get_text(db, "text", text, needed, &needed) == OK);
    db_undo(db);
    return 0;
}

/* Every call for databases says that this isn't one. */
static bool is_no_database(long number, Database *good)
{
    Database *db = (Database *)number;
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char text[4];
    Keys *keys = BAD;
    Stream *changes = BAD;
    const Error wrong = ERROR_BAD_REQUEST;

    db_undo(db);
    return db_get_type(db, "a", &type) == wrong && db_get_bool(db, "a", &boolean) == wrong &&
           db_get_int(db, "a", &integer) == wrong && db_get_decimal(db, "a", &decimal) == wrong &&
           db_get_text(db, "a", text, sizeof text, NULL) == wrong &&
           db_get_comment(db, "a", text, sizeof text, NULL) == wrong &&
           db_set_null(db, "a") == wrong && db_set_int(db, "a", 1) == wrong &&
           db_set_text(db, "a", "x") == wrong && db_set_empty(db, "a", DB_LIST) == wrong &&
           db_set_comment(db, "a", "x") == wrong && db_remove(db, "a") == wrong &&
           db_move(db, "a", db, "b", false) == wrong && db_move(good, "a", db, "b", false) == wrong &&
           db_move(db, "a", good, "b", false) == wrong &&
           db_keys_start(db, "", &keys) == wrong && !keys &&
           db_subscribe(db, "", &changes) == wrong && !changes && db_close(db) == wrong;
}

static bool is_no_keys(long number)
{
    Keys *keys = (Keys *)number, *inside = BAD;
    char name[8];
    DbValue value = { 0 };

    db_keys_end(keys);
    return db_keys_next(keys, name, sizeof name, &value) == ERROR_BAD_REQUEST &&
           db_keys_enter(keys, &inside) == ERROR_BAD_REQUEST && !inside &&
           kernel_call(CALL_DB_KEYS_END, number, 0, 0, 0, 0, 0) == ERROR_BAD_REQUEST;
}

/* One of a type where another is expected, and closed ones. path has {"a": 1}. */
static int handles(const char *path)
{
    Database *db, *closed;
    Keys *keys;
    Stream *changes;
    char name[8];
    DbValue value = { 0 };
    int64_t integer = 0;

    NEED(db_open(path, OPEN_WRITE, &closed, NULL, 0) == OK && db_close(closed) == OK);
    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && db != closed);
    NEED(db_keys_start(db, "", &keys) == OK && db_subscribe(db, "", &changes) == OK);
    const long none[] = { 0, -1, 0x7fffffff, (long)closed };
    for (size_t i = 0; i < sizeof none / sizeof none[0]; i++)
        NEED(is_no_database(none[i], db) && is_no_keys(none[i]));
    NEED(is_no_database((long)keys, db) && is_no_database((long)changes, db));
    NEED(is_no_keys((long)db) && is_no_keys((long)changes));
    NEED(stream_close((Stream *)db) == ERROR_BAD_REQUEST && stream_close((Stream *)keys) == ERROR_BAD_REQUEST);

    /* All of them still work, and the listing goes on without its database. */
    NEED(db_get_int(db, "a", &integer) == OK && integer == 1 && db_close(db) == OK);
    NEED(db_keys_next(keys, name, sizeof name, &value) == OK && same(name, "a") && value.integer == 1);
    NEED(db_keys_next(keys, name, sizeof name, &value) == ERROR_KEYS_END);
    NEED(stream_read(changes, name, sizeof name, NULL, 0) == ERROR_TIME_LIMIT);
    NEED(stream_close(changes) == OK);
    db_keys_end(keys);
    NEED(is_no_keys((long)keys));
    return 0;
}

/* path has {"n": 5, "text": "hello", "list": [1.5, true]}. */
static int listing(const char *path)
{
    Database *db;
    Keys *keys, *inside;
    char name[8], text[6];
    DbValue value = { .text = text, .text_size = 5 };

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_keys_start(db, "none", &keys) == ERROR_NOT_FOUND && !keys);
    NEED(db_keys_start(db, "n", &keys) == ERROR_WRONG_TYPE && !keys);
    NEED(db_keys_start(db, "", &keys) == OK && db_keys_enter(keys, &inside) == ERROR_BAD_REQUEST && !inside);
    NEED(db_keys_next(keys, name, sizeof name, &value) == OK && same(name, "n"));
    NEED(value.type == DB_INT && value.integer == 5 && value.text == text && value.text_size == 5);
    NEED(db_keys_enter(keys, &inside) == ERROR_WRONG_TYPE && !inside);
    NEED(db_keys_next(keys, name, sizeof name, &value) == ERROR_BAD_REQUEST);
    NEED(value.type == DB_TEXT && value.text_size == 6 && value.text == text);
    NEED(db_keys_next(keys, name, 4, &value) == ERROR_BAD_REQUEST && value.type == DB_NULL);
    NEED(value.text_size == 5); /* the name */
    value.text_size = sizeof text;
    NEED(db_keys_next(keys, name, sizeof name, &value) == OK && same(name, "text") && same(text, "hello"));
    NEED(db_keys_next(keys, NULL, 0, &value) == OK && value.type == DB_LIST);
    NEED(db_keys_enter(keys, &inside) == OK && inside != keys);
    NEED(db_keys_next(keys, name, sizeof name, &value) == ERROR_KEYS_END);
    db_keys_end(keys);
    NEED(db_close(db) == OK);
    NEED(db_keys_next(inside, name, sizeof name, &value) == OK && same(name, "0"));
    NEED(value.type == DB_DECIMAL && bits_of(value.decimal) == bits_of(1.5));
    NEED(db_keys_next(inside, name, sizeof name, &value) == OK && same(name, "1"));
    NEED(value.type == DB_BOOL && value.boolean);
    NEED(db_keys_next(inside, name, sizeof name, &value) == ERROR_KEYS_END);
    return 0; /* left open */
}

/* A folder with the files "0000", "0001"... Each has as many bytes as its number, up to 9. */
static int folder(const char *path, const char *count)
{
    Database *db;
    Keys *files, *details;
    char name[NAME_SIZE], field[16], text[32];
    DbValue value = { 0 }, detail = { .text = text };
    int wanted = 0, found = 0;

    for (; *count; count++)
        wanted = wanted * 10 + *count - '0';
    NEED(db_open(path, OPEN_READ, &db, NULL, 0) == OK && db_keys_start(db, "", &files) == OK);
    for (Error e; (e = db_keys_next(files, name, sizeof name, &value)) != ERROR_KEYS_END; found++) {
        bool has_size = false;

        NEED(e == OK && value.type == DB_OBJECT && db_keys_enter(files, &details) == OK);
        for (;;) {
            detail.text_size = sizeof text;
            e = db_keys_next(details, field, sizeof field, &detail);
            if (e != OK)
                break;
            if (same(field, "size"))
                has_size = detail.type == DB_INT && detail.integer == name[3] - '0';
        }
        NEED(e == ERROR_KEYS_END && has_size);
        db_keys_end(details);
    }
    NEED(found == wanted);
    db_keys_end(files);
    return 0;
}

/* Creates a folder and a link, and moves and removes a file; and between two databases. */
static int moving(const char *path)
{
    Database *db, *other;
    Stream *s;
    DbType type;
    int64_t integer = 0;

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_set_empty(db, "sub", DB_OBJECT) == OK && db_set_text(db, "sub/type", "folder") == OK);
    NEED(db_set_empty(db, "link", DB_OBJECT) == OK);
    NEED(db_set_text(db, "link/type", "link") == OK && db_set_text(db, "link/to", "/tmp/m/sub") == OK);
    NEED(db_close(db) == OK);
    NEED(stream_open("/tmp/m/link/file", OPEN_WRITE | OPEN_NEW, &s, 0) == OK && stream_close(s) == OK);
    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_open("/tmp/m/sub", OPEN_WRITE, &other, NULL, 0) == OK);
    NEED(db_move(other, "file", db, "moved.toml", false) == OK && db_close(db) == OK && db_close(other) == OK);

    NEED(db_open("/tmp/m/moved.toml", OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_open("/tmp/m/new.json", OPEN_WRITE | OPEN_CREATE, &other, NULL, 0) == OK);
    NEED(db_set_int(db, "a", 5) == OK && db_move(db, "a", other, "b", false) == OK);
    NEED(db_get_int(other, "b", &integer) == ERROR_NOT_FOUND); /* not yet */
    NEED(db_close(db) == OK && db_get_int(other, "b", &integer) == OK && integer == 5);
    NEED(db_close(other) == OK);

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_remove(db, "moved.toml") == OK && db_remove(db, "new.json") == OK);
    NEED(db_remove(db, "link") == OK && db_remove(db, "sub") == OK && db_close(db) == OK);
    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_get_type(db, "sub", &type) == ERROR_NOT_FOUND || db_get_type(db, "sub", &type) == ERROR_FILE_NOT_FOUND);
    return 0;
}

static int subscribing(const char *path)
{
    Database *db, *other;
    Stream *changes;
    char text[4];
    size_t got = 9;

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && db_open(path, OPEN_READ, &other, NULL, 0) == OK);
    NEED(db_subscribe(other, "a", &changes) == OK && db_close(other) == OK);
    NEED(stream_read(changes, text, sizeof text, &got, 0) == ERROR_TIME_LIMIT);
    NEED(db_set_int(db, "a", 2) == OK && stream_read(changes, text, sizeof text, &got, 0) == ERROR_TIME_LIMIT);
    NEED(db_close(db) == OK && stream_read(changes, text, sizeof text, &got, FOREVER) == OK && got == 0);
    NEED(stream_write(changes, "x", 1, NULL, 0) == ERROR_FILE_READ_ONLY);
    NEED(stream_close(changes) == OK);
    return 0;
}

/* Ends in the way that the letter says: finished, by exit, crashed, or to be stopped. */
static int end(char how)
{
    if (how == 'e')
        program_exit(0);
    if (how == 'c')
        *(volatile int *)BAD = 1;
    if (how == 's') {
        LOG("waiting");
        sleep_ms(FOREVER);
    }
    return 0;
}

/* Sets "a" to the digit, and leaves it open. */
static int leave_changed(const char *path, char how, char digit)
{
    Database *db;

    NEED(db_open(path, OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK);
    NEED(db_set_int(db, "a", digit - '0') == OK);
    return end(how);
}

static int leave_open(const char *path, char how)
{
    Database *db;
    Keys *keys, *inside;
    Stream *changes;
    DbValue value = { 0 };

    for (int i = 0; i < MANY; i++) {
        NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && db_set_int(db, "b", i) == OK);
        NEED(db_keys_start(db, "", &keys) == OK && db_subscribe(db, "", &changes) == OK);
        NEED(db_keys_next(keys, NULL, 0, &value) == OK && db_keys_enter(keys, &inside) == OK);
        if (i % 2)
            db_undo(db);
        if (i % 3 == 0)
            NEED(db_close(db) == OK);
    }
    return end(how);
}

/* The most work for the kernel in one call: values as deep as they can be, read, moved to another file, and
 * saved. */
static int deep(const char *path, const char *other_path)
{
    static char text[4 + 2 * LEVELS + 1] = "a = ";
    Database *db, *other;
    Stream *s;
    DbType type;

    for (int i = 0; i < LEVELS; i++) {
        text[4 + i] = '[';
        text[4 + LEVELS + i] = ']';
    }
    NEED(stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &s, 0) == OK);
    NEED(stream_write(s, text, sizeof text - 1, NULL, 0) == OK && stream_close(s) == OK);
    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_open(other_path, OPEN_WRITE | OPEN_CREATE, &other, NULL, 0) == OK);
    NEED(db_set_int(db, "a/0/0/0/-", 1) == OK);
    NEED(db_move(db, "a", other, "b", false) == OK && db_close(db) == OK && db_close(other) == OK);
    NEED(db_open(other_path, OPEN_READ, &other, NULL, 0) == OK);
    NEED(db_get_type(other, "b/0/0/0/1", &type) == OK && type == DB_INT && db_close(other) == OK);
    return end('s');
}

/* The child of the one below. */
static int use_shared(char how)
{
    Database *db;
    int64_t integer = 0;

    NEED(get_inherited_database("db", &db) == OK);
    NEED(db_get_int(db, "a", &integer) == OK && integer == 3); /* not saved yet */
    NEED(db_set_int(db, "b", 4) == OK);
    return end(how);
}

/* path has {"a": 1}. The first letter of ways is how the child ends, and the second how this one does. */
static int share(const char *path, const char *ways)
{
    const char *args[] = { "child", "i", "", (char[]){ ways[0], '\0' }, NULL };
    Database *db, *info;
    int number;
    int64_t integer = 0;
    char where[24] = "/proc/";
    size_t length = 6;

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && db_set_int(db, "a", 3) == OK);
    const InheritedResource resource = { "db", HANDLE(db) };
    NEED(process_start(&(ProcessDescription){ .path = "/tmp/use-databases", .args = args,
                                              .resources = &resource, .resource_count = 1 }, &number) == OK);
    for (int unit = 1000; unit > 0; unit /= 10)
        if (number >= unit)
            where[length++] = (char)('0' + number / unit % 10);
    where[length] = '\0';
    while (db_open(where, OPEN_READ, &info, NULL, 0) == OK) {
        db_close(info);
        sleep_ms(1);
    }

    /* It has ended, without saving what this one still has open. */
    NEED(db_get_int(db, "b", &integer) == OK && integer == 4);
    NEED(db_open(path, OPEN_READ, &info, NULL, 0) == OK);
    NEED(db_get_int(info, "a", &integer) == OK && integer == 1 && db_close(info) == OK);
    return end(ways[1]);
}

/* Ends the program with this number, by removing it from /proc. */
static int end_other(const char *number)
{
    Database *db;

    NEED(db_open("/proc", OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_remove(db, number) == OK && db_close(db) == OK);
    return 0;
}

/* Bad addresses. The database has {"a": 1, "text": "x"}. */
static int crash(const char *path, char which)
{
    Database *db;
    Keys *keys;
    char text[4];
    int64_t integer;
    size_t needed;
    DbValue value = { 0 }, bad_text = { .text = BAD, .text_size = 1 };

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && db_keys_start(db, "", &keys) == OK);
    NEED(db_set_int(db, "lost", 1) == OK);
    switch (which) {
    case 'a': db_open(BAD, OPEN_READ, &db, NULL, 0); break;
    case 'b': db_open(path, OPEN_READ, BAD, NULL, 0); break;
    case 'c': db_open(path, OPEN_READ, &db, BAD, 0); break;
    case 'd': db_get_type(db, BAD, (DbType *)&integer); break;
    case 'e': db_get_type(db, "a", BAD); break;
    case 'f': db_get_int(db, BAD, &integer); break;
    case 'g': db_get_int(db, "a", BAD); break;
    case 'h': db_get_text(db, "text", BAD, 1, &needed); break;
    case 'i': db_get_text(db, "text", text, (size_t)-1, &needed); break;
    case 'j': db_get_text(db, "text", text, sizeof text, BAD); break;
    case 'k': db_get_text(db, "text", (char *)crash, 4, NULL); break; /* its code */
    case 'l': db_get_comment(db, "text", BAD, 1, NULL); break;
    case 'm': db_get_comment(db, "text", text, sizeof text, BAD); break;
    case 'n': db_set_int(db, BAD, 1); break;
    case 'o': kernel_call(CALL_DB_SET, (long)db, (long)"a", DB_INT, 8, 0, 0); break;
    case 'p': kernel_call(CALL_DB_SET, (long)db, (long)"a", DB_DECIMAL, 8, 0, 0); break;
    case 'q': kernel_call(CALL_DB_SET, (long)db, (long)"a", DB_BOOL, 8, 0, 0); break;
    case 'r': db_set_text(db, "a", NULL); break;
    case 's': db_set_comment(db, "a", BAD); break;
    case 't': db_remove(db, BAD); break;
    case 'u': db_move(db, BAD, db, "b", false); break;
    case 'v': db_move(db, "a", db, BAD, false); break;
    case 'w': db_subscribe(db, "a", BAD); break;
    case 'x': db_keys_start(db, "", BAD); break;
    case 'y': db_keys_start(db, BAD, &keys); break;
    case 'z': db_keys_next(keys, BAD, 4, &value); break;
    case 'A': db_keys_next(keys, text, sizeof text, BAD); break;
    case 'B': db_keys_next(keys, text, sizeof text, &bad_text); break;
    case 'C': db_keys_enter(keys, BAD); break;
    }
    return __LINE__; /* it is still there */
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    const char *path = argv[2], *more = argv[3];
    switch (argv[1][0]) {
    case 'v': return values(path, more[0]);
    case 'o': return opening(path);
    case 'k': return long_keys(path);
    case 't': return long_text(path);
    case 'h': return handles(path);
    case 'l': return listing(path);
    case 'f': return folder(path, more);
    case 'm': return moving(path);
    case 's': return subscribing(path);
    case 'c': return leave_changed(path, more[0], more[1]);
    case 'n': return leave_open(path, more[0]);
    case 'e': return end_other(more);
    case 'p': return share(path, more);
    case 'i': return use_shared(more[0]);
    case 'd': return deep(path, more);
    case 'x': return crash(path, more[0]);
    }
    return -1;
}
