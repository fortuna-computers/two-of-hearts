/* What changes databases and folders: "set" with a path, "unset", "rm" and "mkdir". They use the resolver
 * and allocate memory, so they don't work after a crash. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "database.h"
#include "internal.h"
#include "part.h"
#include "platform.h"
#include "resolver/db-key.h"
#include "resolver/text-value.h"

/* What a command needs. Allocated: the Nano's internal memory, where static variables are, is nearly
 * full. */
typedef struct {
    char path[PATH_BYTES];
    char folder[PATH_BYTES];
    char text[PATH_BYTES];      /* a value that was read again */
    char item[LINE_BYTES + 32]; /* the key of an item that was added to a list */
} Change;

/* NULL after printing why. */
static Change *change_of(const char *word)
{
    Change *c = mem_alloc(sizeof *c);

    if (!c) {
        kshell_print(COLOR_ERROR, "%s\n", error_text(ERROR_NO_MEMORY));
        return NULL;
    }
    if (!path_of(word, c->path)) {
        mem_free(c);
        return NULL;
    }
    return c;
}

/* Gives the module the changes, if there was no error yet. After one they are forgotten, so that
 * db_close doesn't try again. */
static Error finish(Database *db, Error e)
{
    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

/* NULL after printing why. */
static Database *open_database(Change *c)
{
    Database *db;
    int line;
    Error e = db_open(c->path, OPEN_WRITE, &db, &line, OPEN_LIMIT_MS);

    if (e == ERROR_BAD_TEXT)
        path_print_bad_text(c->path, line);
    else if (e != OK)
        path_print_error(c->path, e);
    return db;
}

/* Of a value, so not "", which is all of them. */
static bool check_key(const char *key)
{
    if (*key && db_key_is_valid(key))
        return true;
    kshell_print(COLOR_ERROR, "\"%s\" isn't a key: names with / between them, and ~0 for a ~\n", key);
    return false;
}

/* ---- set: from the word to a value ---- */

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

static bool read_whole(const char *word, int64_t *value)
{
    bool negative = word[0] == '-';
    const char *digits = word + negative;
    bool hexadecimal = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');
    Node node;

    if (hexadecimal)
        digits += 2;
    size_t length = strspn(digits, hexadecimal ? "0123456789abcdefABCDEF" : "0123456789");
    if (length == 0 || digits[length] ||
        text_read_whole(digits, digits + length, hexadecimal ? 16 : 10, negative, &node) != OK)
        return false;
    *value = node.integer;
    return true;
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
    Node node;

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
    if (*at || text_read_decimal(word, at, &node) != OK)
        return false;
    *value = node.decimal;
    return true;
}

/* By how it looks. */
static DbValue new_value(char *word)
{
    DbValue value = { .text = word };

    value.type = read_bool(word, &value.boolean)      ? DB_BOOL
                 : read_whole(word, &value.integer)   ? DB_INT
                 : read_decimal(word, &value.decimal) ? DB_DECIMAL
                                                      : DB_TEXT;
    return value;
}

/* Of the type that the key has. False, after printing what it must be. */
static bool same_type_value(const char *key, DbType type, char *word, DbValue *value)
{
    const char *wanted = NULL;

    *value = (DbValue){ .type = type, .text = word };
    if (type == DB_BOOL && !read_yes_no(word, &value->boolean))
        wanted = "true or false";
    else if (type == DB_INT && !read_whole(word, &value->integer))
        wanted = "a whole number, of at most 64 bits";
    else if (type == DB_DECIMAL && !read_decimal(word, &value->decimal))
        wanted = "a number";
    else if (type == DB_LIST)
        wanted = "a list; use edit";
    else if (type == DB_OBJECT)
        wanted = "an object, with values inside; use edit";
    if (wanted)
        kshell_print(COLOR_ERROR, "%s is %s\n", key, wanted);
    return !wanted;
}

static Error set_value(Database *db, const char *key, const DbValue *value)
{
    switch (value->type) {
    case DB_BOOL: return db_set_bool(db, key, value->boolean);
    case DB_INT: return db_set_int(db, key, value->integer);
    case DB_DECIMAL: return db_set_decimal(db, key, value->decimal);
    default: return db_set_text(db, key, value->text);
    }
}

/* ---- set: the value that it has now ---- */

/* "players/-" was a new item: from here on it is "players/2". Another key stays. */
static const char *key_now(Change *c, Database *db, const char *key)
{
    const char *slash = strrchr(key, '/');
    size_t before = slash ? (size_t)(slash - key) + 1 : 0; /* with the "/" */
    DbType type;

    if (strcmp(key + before, "-") != 0)
        return key;
    snprintf(c->item, sizeof c->item, "%.*s", slash ? (int)before - 1 : 0, key);
    if (db_get_type(db, c->item, &type) != OK || type != DB_LIST)
        return key;
    unsigned count = 0;
    do
        snprintf(c->item, sizeof c->item, "%.*s%u", (int)before, key, count++);
    while (db_get_type(db, c->item, &type) == OK);
    snprintf(c->item, sizeof c->item, "%.*s%u", (int)before, key, count - 2);
    return c->item;
}

static Error print_decimal(const char *key, double decimal)
{
    TextWriter w = { 0 };
    char *text;
    size_t size;

    text_put_decimal(&w, decimal);
    Error e = text_finish(&w, &text, &size);
    if (e == OK)
        kshell_print(COLOR_NORMAL, "%s is %.*s\n", key, (int)size, text);
    mem_free(text);
    return e;
}

/* "volume is 40". A text has quotes, or 40 could be one. */
static void print_value(Change *c, Database *db, const char *key)
{
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;

    key = key_now(c, db, key);
    Error e = db_get_type(db, key, &type);
    if (e == OK && type == DB_BOOL && (e = db_get_bool(db, key, &boolean)) == OK) {
        kshell_print(COLOR_NORMAL, "%s is %s\n", key, boolean ? "true" : "false");
    } else if (e == OK && type == DB_INT && (e = db_get_int(db, key, &integer)) == OK) {
        kshell_print(COLOR_NORMAL, "%s is %" PRId64 "\n", key, integer);
    } else if (e == OK && type == DB_DECIMAL && (e = db_get_decimal(db, key, &decimal)) == OK) {
        e = print_decimal(key, decimal);
    } else if (e == OK && type == DB_TEXT &&
               (e = db_get_text(db, key, c->text, sizeof c->text, NULL)) == OK) {
        path_hide_controls(c->text);
        kshell_print(COLOR_NORMAL, "%s is \"%s\"\n", key, c->text);
    }
    if (e != OK)
        kshell_print(COLOR_ERROR, "%s was set, but can't be read: %s\n", key, error_text(e));
}

static void set_in(Change *c, Database *db, const char *key, char *word)
{
    DbType type;
    DbValue value;
    Error e = db_get_type(db, key, &type);

    if (e == ERROR_NOT_FOUND || (e == OK && type == DB_NULL)) {
        value = new_value(word);
        e = OK;
    } else if (e == OK && !same_type_value(key, type, word, &value)) {
        return;
    }
    if (e == OK)
        e = finish(db, set_value(db, key, &value));
    if (e == OK)
        print_value(c, db, key);
    else
        kshell_print(COLOR_ERROR, "%s wasn't set: %s\n", key, error_text(e));
}

void set_key(unsigned count, char **words)
{
    if (part_after_crash()) {
        kshell_print(COLOR_ERROR, "set with a path: not after a crash\n");
        return;
    }
    if (count != 3) {
        kshell_print(COLOR_ERROR, count < 3 ? "usage: set PATH KEY VALUE\n"
                                            : "a text with spaces goes between quotes\n");
        return;
    }
    if (!check_key(words[1]))
        return;
    Change *c = change_of(words[0]);
    if (!c)
        return;
    Database *db = open_database(c);
    if (db) {
        set_in(c, db, words[1], words[2]);
        db_close(db);
    }
    mem_free(c);
}

/* ---- unset ---- */

static void unset_in(Database *db, const char *key)
{
    Error e = finish(db, db_remove(db, key));

    if (e == ERROR_NOT_FOUND)
        kshell_print(COLOR_ERROR, "%s: no such key\n", key);
    else if (e != OK)
        kshell_print(COLOR_ERROR, "%s wasn't removed: %s\n", key, error_text(e));
}

static void run_unset(unsigned count, char **words)
{
    ResourceType type;

    (void)count;
    if (!check_key(words[1]))
        return;
    Change *c = change_of(words[0]);
    if (!c)
        return;
    if (path_type(c->path, &type) == OK && type == RESOURCE_FOLDER) {
        path_hide_controls(c->path);
        kshell_print(COLOR_ERROR, "%s: is a folder; rm removes files\n", c->path);
    } else {
        Database *db = open_database(c); /* an error of path_type comes again */

        if (db) {
            unset_in(db, words[1]);
            db_close(db);
        }
    }
    mem_free(c);
}

/* ---- rm and mkdir ---- */

typedef Error ChangeName(Database *folder, const char *key);

static Error remove_name(Database *folder, const char *key)
{
    Error e = db_remove(folder, key);

    return e == ERROR_NOT_FOUND ? ERROR_FILE_NOT_FOUND : e;
}

static Error create_folder(Database *folder, const char *key)
{
    Error e = db_set_empty(folder, key, DB_OBJECT);

    if (e != OK)
        return e;
    char *type = db_key_inside(key, "type");
    if (!type)
        return ERROR_NO_MEMORY;
    e = db_set_text(folder, type, "folder");
    mem_free(type);
    return e;
}

/* Only in a folder: otherwise "rm notes.toml/title" would remove a key. */
static Error change_in_folder(const char *folder, const char *name, ChangeName *change)
{
    ResourceType type;
    Database *db;
    Error e = path_type(folder, &type);

    if (e == OK && type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e != OK)
        return e;
    char *key = db_key_inside("", name);
    if (!key)
        return ERROR_NO_MEMORY;
    e = db_open(folder, OPEN_WRITE, &db, NULL, OPEN_LIMIT_MS);
    if (e == OK) {
        e = finish(db, change(db, key));
        db_close(db);
    }
    mem_free(key);
    return e;
}

static void change_name(const char *word, ChangeName *change)
{
    Change *c = change_of(word);

    if (!c)
        return;
    const char *name = path_split(c->path, c->folder);
    Error e = *name ? change_in_folder(c->folder, name, change) : ERROR_FILE_EXISTS; /* "/" */
    if (e != OK)
        path_print_error(c->path, e);
    mem_free(c);
}

/* Is the last name, as it was typed, one? Not in "/", "", "." and "..". */
static bool ends_in_name(const char *word)
{
    size_t end = strlen(word), start;

    while (end > 0 && word[end - 1] == '/')
        end--;
    for (start = end; start > 0 && word[start - 1] != '/'; start--)
        ;
    size_t length = end - start;
    return length > 2 || strspn(word + start, ".") < length;
}

static void run_rm(unsigned count, char **words)
{
    (void)count;
    if (ends_in_name(words[0]))
        change_name(words[0], remove_name);
    else
        kshell_print(COLOR_ERROR, "\"%s\": rm needs the name of what to remove\n", words[0]);
}

static void run_mkdir(unsigned count, char **words)
{
    (void)count;
    change_name(words[0], create_folder);
}

/* ---- Tab ---- */

/* On the heap from candidate 0 until the last one. */
typedef struct {
    Keys *keys;
    size_t before; /* up to the last "/" of the word, with it */
    char candidate[LINE_BYTES + 2 * NAME_SIZE + 2]; /* that, the name as in a key, and "/" */
    char name[NAME_SIZE];
    char path[PATH_BYTES];
    char *text; /* room for the texts, which nobody reads */
    size_t text_size;
} KeyCompletion;

static KeyCompletion *completion;

static void end_completion(void)
{
    if (completion) {
        if (completion->keys)
            db_keys_end(completion->keys);
        mem_free(completion->text);
    }
    mem_free(completion);
    completion = NULL;
}

/* False if there is nothing to go through. No key begins with "/". */
static bool start_completion(const char *path_word, const char *word)
{
    const char *slash = strrchr(word, '/');
    Database *db;

    completion = mem_alloc(sizeof *completion);
    if (!completion)
        return false;
    completion->keys = NULL;
    completion->text = NULL;
    completion->text_size = 0;
    completion->before = slash ? (size_t)(slash - word) + 1 : 0;
    memcpy(completion->candidate, word, completion->before);
    completion->candidate[slash ? completion->before - 1 : 0] = '\0'; /* what they are inside of */
    if (slash == word || !path_join(path_word, completion->path) ||
        db_open(completion->path, OPEN_READ, &db, NULL, OPEN_LIMIT_MS) != OK)
        return false;
    Error e = db_keys_start(db, completion->candidate, &completion->keys);
    db_close(db); /* the keys go on */
    if (slash)
        completion->candidate[completion->before - 1] = '/';
    return e == OK;
}

/* The next name, also of a long text. Those that are too long for a line are skipped. */
static Error next_name(KeyCompletion *c, DbType *type)
{
    bool skip = false;

    for (;;) {
        DbValue value = { .text = c->text, .text_size = c->text_size };
        Error e = db_keys_next(c->keys, skip ? NULL : c->name, sizeof c->name, &value);

        if (e == ERROR_BAD_REQUEST && value.type == DB_TEXT && value.text_size > c->text_size) {
            mem_free(c->text);
            c->text = mem_alloc(value.text_size);
            c->text_size = c->text ? value.text_size : 0;
            if (!c->text)
                return ERROR_NO_MEMORY;
        } else if (e == ERROR_BAD_REQUEST && !skip) {
            skip = true;
        } else if (e == OK && skip) {
            skip = false;
        } else {
            *type = value.type;
            return e;
        }
    }
}

const char *complete_key(const char *path_word, const char *word, unsigned n)
{
    DbType type;

    if (part_after_crash())
        return NULL;
    if (n == 0) {
        end_completion();
        if (!start_completion(path_word, word)) {
            end_completion();
            return NULL;
        }
    }
    if (!completion)
        return NULL;
    KeyCompletion *c = completion;
    char *key = c->candidate + c->before;
    const char *begun = word + c->before;
    while (next_name(c, &type) == OK) {
        db_key_write(c->name, key, 2 * NAME_SIZE);
        if (strncmp(key, begun, strlen(begun)) != 0 || path_has_controls(key))
            continue;
        if (type == DB_LIST || type == DB_OBJECT)
            strcat(key, "/");
        return c->candidate;
    }
    end_completion();
    return NULL;
}

static const char *complete_unset(unsigned count, char **words, unsigned n)
{
    return count == 1 ? complete_path(words[0], n) :
           count == 2 ? complete_key(words[0], words[1], n) : NULL;
}

static const char *complete_first(unsigned count, char **words, unsigned n)
{
    return count == 1 ? complete_path(words[0], n) : NULL;
}

const KshellCommand change_commands[] = {
    { "unset", "PATH KEY", "removes a value of a database", false, run_unset, complete_unset },
    { "rm", "PATH", "removes a file, a link or an empty folder", false, run_rm, complete_first },
    { "mkdir", "PATH", "creates a folder", false, run_mkdir, complete_first },
    { 0 },
};
