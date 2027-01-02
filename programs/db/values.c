/* Reading a value of a database into memory, and setting one from a word of the command line. */
#define _GNU_SOURCE /* strdup */
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "db.h"

#define LEVELS 40 /* a database has at most 32 */
#define TEXT_FIRST 256
#define READS 5

/* ---- Reading ---- */

/* Into memory of its own. Others may make it longer between two calls. */
static Error read_text(Database *db, const char *key, char **text)
{
    size_t size = TEXT_FIRST;

    for (;;) {
        size_t needed = 0;

        free(*text);
        *text = malloc(size);
        if (!*text)
            return ERROR_NO_MEMORY;

        Error e = res2h_db_get_text(db, key, *text, size, &needed);

        if (e != ERROR_BAD_REQUEST || needed <= size)
            return e;
        size = needed;
    }
}

/* Not what is inside a list or object. */
static Error read_simple(Database *db, const char *key, Value *value)
{
    DbType type;
    Error e = res2h_db_get_type(db, key, &type);

    if (e != OK)
        return e;
    value->type = type;
    switch (type) {
    case DB_BOOL: return res2h_db_get_bool(db, key, &value->boolean);
    case DB_INT: return res2h_db_get_int(db, key, &value->integer);
    case DB_DECIMAL: return res2h_db_get_decimal(db, key, &value->decimal);
    case DB_TEXT: return read_text(db, key, &value->text);
    default: return OK;
    }
}

/* The next value, with its text in memory of its own. */
static Error next_value(Keys *keys, char *name, DbValue *value)
{
    size_t size = TEXT_FIRST;

    for (;;) {
        char *text = malloc(size);

        if (!text)
            return ERROR_NO_MEMORY;
        *value = (DbValue){ .text = text, .text_size = size };

        Error e = res2h_db_keys_next(keys, name, NAME_SIZE, value);

        if (e == OK)
            return OK; /* value->text is the caller's */
        free(text);
        value->text = NULL;
        if (e != ERROR_BAD_REQUEST || value->text_size <= size)
            return e;
        size = value->text_size;
    }
}

static Error load_keys(Keys *keys, Value *parent, int level)
{
    char name[NAME_SIZE];
    size_t room = 0;
    DbValue next;
    Error e;

    if (level == LEVELS)
        return ERROR_NOT_SUPPORTED;
    while ((e = next_value(keys, name, &next)) == OK) {
        if (parent->count == room) {
            Value *items = realloc(parent->items, (room = room * 2 + 8) * sizeof *items);

            if (!items) {
                free(next.text);
                return ERROR_NO_MEMORY;
            }
            parent->items = items;
        }

        Value *item = &parent->items[parent->count++];

        *item = (Value){ .type = next.type, .boolean = next.boolean, .integer = next.integer, .decimal = next.decimal };
        if (next.type == DB_TEXT) {
            char *shrunk = realloc(next.text, strlen(next.text) + 1); /* a folder has thousands */

            item->text = shrunk ? shrunk : next.text;
        } else {
            free(next.text);
        }
        if (parent->type == DB_OBJECT && !(item->name = strdup(name)))
            return ERROR_NO_MEMORY;
        if (item->type == DB_LIST || item->type == DB_OBJECT) {
            Keys *inside;

            e = res2h_db_keys_enter(keys, &inside);
            if (e != OK)
                return e;
            e = load_keys(inside, item, level + 1);
            res2h_db_keys_end(inside);
            if (e != OK)
                return e;
        }
    }
    return e == ERROR_KEYS_END ? OK : e;
}

static Error load_inside(Database *db, const char *inside, Value *value)
{
    Keys *keys;
    Error e = res2h_db_keys_start(db, inside, &keys);

    if (e != OK)
        return e;
    e = load_keys(keys, value, 0);
    res2h_db_keys_end(keys);
    return e;
}

Error value_read(Database *db, const char *key, Value *value)
{
    for (int tries = 1;; tries++) {
        Error e = read_simple(db, key, value);

        if (e == OK && (value->type == DB_LIST || value->type == DB_OBJECT))
            e = load_inside(db, key, value);
        if (e != ERROR_WRONG_TYPE || tries == READS)
            return e;
        value_free(value); /* another type was set meanwhile */
        *value = (Value){ 0 };
    }
}

void value_free(Value *value)
{
    for (size_t i = 0; i < value->count; i++)
        value_free(&value->items[i]);
    free(value->items);
    free(value->name);
    free(value->text);
}

/* ---- From a word, by the rules of kshell's "set" ---- */

static bool read_bool(const char *word, bool *value)
{
    *value = strcmp(word, "true") == 0;
    return *value || strcmp(word, "false") == 0;
}

static bool read_yes_no(const char *word, bool *value)
{
    if (read_bool(word, value))
        return true;
    *value = strcmp(word, "yes") == 0;
    return *value || strcmp(word, "no") == 0;
}

/* Decimal or 0x, of 64 bits. */
static bool read_whole(const char *word, int64_t *value)
{
    const char *digits = word + (word[0] == '-');
    bool hexadecimal = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');

    if (hexadecimal)
        digits += 2;

    size_t length = strspn(digits, hexadecimal ? "0123456789abcdefABCDEF" : "0123456789");

    if (length == 0 || digits[length])
        return false;
    errno = 0;
    *value = strtoll(word, NULL, hexadecimal ? 16 : 10); /* not 0, or "010" would be eight */
    return errno == 0;
}

/* Moves *at after the digits, and returns how many there were. */
static size_t skip_digits(const char **at)
{
    size_t length = strspn(*at, "0123456789");

    *at += length;
    return length;
}

/* Also a whole number. */
static bool read_decimal(const char *word, double *value)
{
    const char *at = word + (word[0] == '-');
    int64_t whole;

    if (read_whole(word, &whole)) {
        *value = (double)whole;
        return true;
    }

    size_t digits = skip_digits(&at);

    if (*at == '.') {
        at++;
        digits += skip_digits(&at);
    }
    if (digits == 0)
        return false;
    if (*at == 'e' || *at == 'E') {
        at++;
        at += *at == '-' || *at == '+';
        if (skip_digits(&at) == 0)
            return false;
    }
    if (*at)
        return false;
    *value = strtod(word, NULL);
    return isfinite(*value);
}

/* By how it looks. */
static DbType new_type(const char *word)
{
    bool boolean;
    int64_t whole;
    double decimal;

    return read_bool(word, &boolean)      ? DB_BOOL
           : read_whole(word, &whole)     ? DB_INT
           : read_decimal(word, &decimal) ? DB_DECIMAL
                                          : DB_TEXT;
}

Error value_set_word(Database *db, const char *key, const char *word, const char **wanted)
{
    DbType type;
    bool boolean;
    int64_t whole;
    double decimal;
    Error e = res2h_db_get_type(db, key, &type);

    *wanted = NULL;
    if (e == ERROR_NOT_FOUND || (e == OK && type == DB_NULL))
        type = new_type(word);
    else if (e != OK)
        return e;
    switch (type) {
    case DB_BOOL:
        if (read_yes_no(word, &boolean))
            return res2h_db_set_bool(db, key, boolean);
        *wanted = "true or false";
        break;
    case DB_INT:
        if (read_whole(word, &whole))
            return res2h_db_set_int(db, key, whole);
        *wanted = "a whole number, of at most 64 bits";
        break;
    case DB_DECIMAL:
        if (read_decimal(word, &decimal))
            return res2h_db_set_decimal(db, key, decimal);
        *wanted = "a number";
        break;
    case DB_LIST: *wanted = "a list: only the values inside it can be set"; break;
    case DB_OBJECT: *wanted = "an object: only the values inside it can be set"; break;
    default:
        e = res2h_db_set_text(db, key, word);
        if (e != ERROR_BAD_REQUEST)
            return e;
        *wanted = "a text in UTF-8"; /* the key is right, or its type would be an error */
    }
    return ERROR_WRONG_TYPE;
}
