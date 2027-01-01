/* dbget, dbset and dbremove. What they do: doc/user/shell.md */
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "shell.h"

#define OPEN_LIMIT_MS 5000

static int fail(const char *command, const char *what, const char *why)
{
    fprintf(stderr, "%s: %s: %s\n", command, what, why);
    return RESULT_FAILED;
}

static bool full_path(const char *command, const char *word, char *path)
{
    Error e = b2h_program_full_path(word, path, PATH_SIZE);

    if (e != OK)
        fail(command, word, res2h_error_text(e));
    return e == OK;
}

/* NULL after saying why. */
static Database *open_database(const char *command, const char *word, unsigned how)
{
    char path[PATH_SIZE];
    Database *db;
    int line;

    if (!full_path(command, word, path))
        return NULL;

    Error e = res2h_db_open(path, how, &db, &line, OPEN_LIMIT_MS);

    if (e == ERROR_BAD_TEXT) {
        size_t size = strlen(path);
        bool json = size > 5 && strcmp(path + size - 5, ".json") == 0; /* as the resolver chooses */

        fprintf(stderr, "%s: %s, line %d: not valid %s\n", command, word, line, json ? "JSON" : "TOML");
    } else if (e != OK) {
        fail(command, word, res2h_error_text(e));
    }
    return e == OK ? db : NULL;
}

static int bad_key(const char *command, const char *key)
{
    fprintf(stderr, "%s: \"%s\" isn't a key: names with / between them, and ~0 for a ~\n", command, key);
    return RESULT_FAILED;
}

/* Of the value at a key, not of what is inside a list or object. Its text is to be freed. */
static Error get_value(Database *db, const char *key, Value *value)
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
    case DB_TEXT: {
        char none;
        size_t needed = 0;

        e = res2h_db_get_text(db, key, &none, 0, &needed);
        if (e != ERROR_BAD_REQUEST || needed == 0)
            return e == OK ? ERROR_BAD_REQUEST : e;
        value->text = malloc(needed);
        return value->text ? res2h_db_get_text(db, key, value->text, needed, NULL) : ERROR_NO_MEMORY;
    }
    default: return OK;
    }
}

/* ---- dbget ---- */

/* The last name of a key, as it is, without ~0, ~1 and ~2. */
static char *last_name(const char *key)
{
    const char *slash = strrchr(key, '/');
    const char *from = slash ? slash + 1 : key;
    char *name = malloc(strlen(from) + 1), *to = name;

    if (!name)
        return NULL;
    for (; *from; from++) {
        if (*from != '~') {
            *to++ = *from;
        } else if (from[1]) {
            from++;
            if (*from != '2')
                *to++ = *from == '1' ? '/' : '~';
        }
    }
    *to = '\0';
    return name;
}

/* A simple value alone, without quotes; a list or object as TOML. A list has its name there, since a TOML document is
 * an object. */
static Error print_value(Database *db, const char *key)
{
    Value value = { 0 };
    Error e = *key ? get_value(db, key, &value) : res2h_db_get_type(db, key, &value.type);

    if (e != OK) {
        value_free(&value);
        return e;
    }
    if (value.type != DB_LIST && value.type != DB_OBJECT) {
        if (value.type == DB_TEXT)
            fputs(value.text, stdout);
        else
            toml_write_simple(&value);
        putchar('\n');
    } else if ((e = value_load(db, key, &value)) == OK) {
        Value root = value;

        if (*key && value.type == DB_LIST) {
            value.name = last_name(key);
            root = (Value){ .type = DB_OBJECT, .items = &value, .count = 1 };
            if (!value.name)
                e = ERROR_NO_MEMORY;
        }
        if (e == OK && (root.type != DB_OBJECT || !toml_can_write(&root)))
            e = ERROR_NOT_SUPPORTED;
        if (e == OK)
            toml_write_document(&root);
    }
    value_free(&value);
    return e;
}

int command_dbget(int count, char **args)
{
    if (count < 2 || count > 3)
        return command_usage("dbget");

    const char *key = count > 2 ? args[2] : "";
    Database *db = open_database("dbget", args[1], OPEN_READ);

    if (!db)
        return RESULT_FAILED;

    Error e = print_value(db, key);

    res2h_db_close(db);
    if (e == OK)
        return 0;
    if (e == ERROR_BAD_REQUEST)
        return bad_key("dbget", key);
    if (e == ERROR_NOT_FOUND)
        return fail("dbget", key, "no such key");
    if (e == ERROR_NOT_SUPPORTED)
        return fail("dbget", args[1], "TOML can't write it: it has a null, or is a list as a whole");
    return fail("dbget", args[1], res2h_error_text(e));
}

/* ---- dbset: from the word to a value, by the rules of kshell's "set" ---- */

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
static Value new_value(char *word)
{
    Value value = { .text = word };

    value.type = read_bool(word, &value.boolean)      ? DB_BOOL
                 : read_whole(word, &value.integer)   ? DB_INT
                 : read_decimal(word, &value.decimal) ? DB_DECIMAL
                                                      : DB_TEXT;
    return value;
}

/* Of the type that the key has. False, after saying what it must be. */
static bool same_type_value(const char *key, DbType type, char *word, Value *value)
{
    const char *wanted = NULL;

    *value = (Value){ .type = type, .text = word };
    if (type == DB_BOOL && !read_yes_no(word, &value->boolean))
        wanted = "true or false";
    else if (type == DB_INT && !read_whole(word, &value->integer))
        wanted = "a whole number, of at most 64 bits";
    else if (type == DB_DECIMAL && !read_decimal(word, &value->decimal))
        wanted = "a number";
    else if (type == DB_LIST)
        wanted = "a list: only the values inside it can be set";
    else if (type == DB_OBJECT)
        wanted = "an object: only the values inside it can be set";
    if (wanted)
        fprintf(stderr, "dbset: %s is %s\n", key, wanted);
    return !wanted;
}

static Error set_value(Database *db, const char *key, const Value *value)
{
    switch (value->type) {
    case DB_BOOL: return res2h_db_set_bool(db, key, value->boolean);
    case DB_INT: return res2h_db_set_int(db, key, value->integer);
    case DB_DECIMAL: return res2h_db_set_decimal(db, key, value->decimal);
    default: return res2h_db_set_text(db, key, value->text);
    }
}

/* "players/-" was a new item: from here on it is "players/2". Another key stays. To be freed; NULL: no memory. */
static char *key_now(Database *db, const char *key)
{
    const char *slash = strrchr(key, '/');
    int before = slash ? (int)(slash - key) + 1 : 0; /* with the "/" */
    size_t size = strlen(key) + 24;
    char *now = malloc(size);
    DbType type;

    if (!now)
        return NULL;
    strcpy(now, key);
    if (strcmp(key + before, "-") != 0)
        return now;
    snprintf(now, size, "%.*s", before ? before - 1 : 0, key);
    if (res2h_db_get_type(db, now, &type) != OK || type != DB_LIST) {
        strcpy(now, key);
        return now;
    }

    unsigned count = 0;

    do
        snprintf(now, size, "%.*s%u", before, key, count++);
    while (res2h_db_get_type(db, now, &type) == OK);
    snprintf(now, size, "%.*s%u", before, key, count - 2);
    return now;
}

/* "volume is 40". A text has quotes, or 40 could be one. */
static int show_set(Database *db, const char *key)
{
    char *now = key_now(db, key);
    Value value = { 0 };
    Error e = now ? get_value(db, now, &value) : ERROR_NO_MEMORY;
    int result = 0;

    if (e == OK) {
        printf("%s is ", now);
        toml_write_simple(&value);
        putchar('\n');
    } else {
        fprintf(stderr, "dbset: %s was set, but can't be read: %s\n", key, res2h_error_text(e));
        result = RESULT_FAILED;
    }
    value_free(&value);
    free(now);
    return result;
}

static int set_in(Database *db, const char *key, char *word)
{
    DbType type;
    Value value;
    Error e = res2h_db_get_type(db, key, &type);

    if (e == ERROR_NOT_FOUND || (e == OK && type == DB_NULL)) {
        value = new_value(word);
        e = OK;
    } else if (e == OK && !same_type_value(key, type, word, &value)) {
        return RESULT_FAILED;
    }
    if (e == ERROR_BAD_REQUEST)
        return bad_key("dbset", key);
    if (e == OK)
        e = set_value(db, key, &value);
    if (e == OK)
        e = res2h_flush(HANDLE(db), NULL);
    if (e == OK)
        return show_set(db, key);
    res2h_db_undo(db); /* or the close would try again */
    fprintf(stderr, "dbset: %s wasn't set: %s\n", key, res2h_error_text(e));
    return RESULT_FAILED;
}

int command_dbset(int count, char **args)
{
    if (count != 4) {
        if (count > 4)
            fprintf(stderr, "dbset: a text with spaces goes between quotes\n");
        return command_usage("dbset");
    }
    if (!*args[2]) /* all of it */
        return bad_key("dbset", args[2]);

    Database *db = open_database("dbset", args[1], OPEN_WRITE);

    if (!db)
        return RESULT_FAILED;

    int result = set_in(db, args[2], args[3]);

    res2h_db_close(db);
    return result;
}

/* ---- dbremove ---- */

static bool is_folder(const char *word)
{
    char path[PATH_SIZE];
    B2hFolder *folder;

    if (b2h_program_full_path(word, path, PATH_SIZE) != OK || b2h_folder_open(path, &folder) != OK)
        return false;
    b2h_folder_close(folder);
    return true;
}

/* All of them, or none. */
static int remove_from(Database *db, int count, char **keys)
{
    const char *key = keys[0];
    Error e = OK;

    for (int i = 0; e == OK && i < count; i++) {
        key = keys[i];
        e = *key ? res2h_db_remove(db, key) : ERROR_BAD_REQUEST;
    }
    if (e == OK) {
        e = res2h_flush(HANDLE(db), NULL);
        if (e == OK)
            return 0;
        key = "nothing";
    }
    res2h_db_undo(db);
    if (e == ERROR_BAD_REQUEST)
        return bad_key("dbremove", key);
    if (e == ERROR_NOT_FOUND)
        return fail("dbremove", key, "no such key");
    fprintf(stderr, "dbremove: %s wasn't removed: %s\n", key, res2h_error_text(e));
    return RESULT_FAILED;
}

int command_dbremove(int count, char **args)
{
    if (count < 3)
        return command_usage("dbremove");
    if (is_folder(args[1]))
        return fail("dbremove", args[1], "is a folder, use rm");

    Database *db = open_database("dbremove", args[1], OPEN_WRITE);

    if (!db)
        return RESULT_FAILED;

    int result = remove_from(db, count - 2, args + 2);

    res2h_db_close(db);
    return result;
}
