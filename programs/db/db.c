/* db: shows and changes databases from the command line. What it does: doc/user/db.md */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "db.h"

#define PATH_SIZE 1024
#define OPEN_LIMIT_MS 5000

#define RESULT_FAILED 1
#define RESULT_USAGE 2

typedef struct {
    const char *name, *usage;
    int least, most; /* arguments, with the path */
    int (*run)(int count, char **args); /* args[0] is the path */
} Command;

/* ---- Errors ---- */

static int fail(const char *what, const char *why)
{
    fprintf(stderr, "db: %s: %s\n", what, why);
    return RESULT_FAILED;
}

/* For an error about a key. */
static int fail_key(const char *key, Error e)
{
    if (e == ERROR_BAD_REQUEST) {
        fprintf(stderr, "db: \"%s\" isn't a key: names with / between them, and ~0 for a ~\n", key);
        return RESULT_FAILED;
    }
    return fail(key, e == ERROR_NOT_FOUND ? "no such key" : res2h_error_text(e));
}

/* ---- Opening ---- */

static bool full_path(const char *word, char path[PATH_SIZE])
{
    Error e = b2h_program_full_path(word, path, PATH_SIZE);

    if (e != OK)
        fail(word, res2h_error_text(e));
    return e == OK;
}

/* NULL after saying why. */
static Database *open_database(const char *word, unsigned how)
{
    char path[PATH_SIZE];
    Database *db;
    int line;

    if (!full_path(word, path))
        return NULL;

    Error e = res2h_db_open(path, how, &db, &line, OPEN_LIMIT_MS);

    if (e == ERROR_BAD_TEXT) {
        size_t size = strlen(path);
        bool json = size > 5 && strcmp(path + size - 5, ".json") == 0; /* as the resolver chooses */

        fprintf(stderr, "db: %s, line %d: not valid %s\n", word, line, json ? "JSON" : "TOML");
    } else if (e != OK) {
        fail(word, res2h_error_text(e));
    }
    return e == OK ? db : NULL;
}

/* ---- list ---- */

/* Where a value is, from the inside out. The first one has the KEY of the command line, or "". */
typedef struct Place Place;
struct Place {
    const Place *above;
    const char *name; /* NULL: an item of a list */
    size_t position;
};

/* As it is written in a key. */
static void write_name(const char *name)
{
    if (!*name)
        fputs("~2", stdout);
    for (; *name; name++) {
        if (*name == '~')
            fputs("~0", stdout);
        else if (*name == '/')
            fputs("~1", stdout);
        else
            putchar(*name);
    }
}

static void write_place(const Place *place)
{
    if (!place->above) {
        fputs(place->name, stdout);
        return;
    }
    write_place(place->above);
    if (place->above->above || *place->above->name)
        putchar('/');
    if (place->name)
        write_name(place->name);
    else
        printf("%zu", place->position);
}

static void list_value(const Place *place, const Value *value)
{
    bool list = value->type == DB_LIST, simple = !list && value->type != DB_OBJECT;

    for (size_t i = 0; i < value->count; i++) {
        Place inside = { .above = place, .name = value->items[i].name, .position = i };

        list_value(&inside, &value->items[i]);
    }
    if (value->count > 0)
        return;
    if (place->above || *place->name) { /* the whole database has no key */
        write_place(place);
        fputs(" = ", stdout);
    }
    if (simple)
        toml_write_simple(value);
    else
        fputs(list ? "[]" : "{}", stdout);
    putchar('\n');
}

static int run_list(int count, char **args)
{
    Place start = { .name = count > 1 ? args[1] : "" };
    Database *db = open_database(args[0], OPEN_READ);
    Value value = { 0 };

    if (!db)
        return RESULT_FAILED;

    Error e = value_read(db, start.name, &value);

    res2h_db_close(db);
    if (e == OK)
        list_value(&start, &value);
    value_free(&value);
    return e == OK ? 0 : fail_key(start.name, e);
}

/* ---- get ---- */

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

/* A list or object as TOML. A list has its name there, since a TOML document is an object. Takes what the value has. */
static Error write_document(const char *key, Value *value)
{
    Value root = *value;

    if (*key && value->type == DB_LIST) {
        value->name = last_name(key);
        if (!value->name)
            return ERROR_NO_MEMORY;
        root = (Value){ .type = DB_OBJECT, .items = value, .count = 1 };
    }
    if (root.type != DB_OBJECT || !toml_can_write(&root))
        return ERROR_NOT_SUPPORTED;
    toml_write_document(&root);
    return OK;
}

/* A simple value alone, without quotes. */
static Error write_value(Database *db, const char *key)
{
    Value value = { 0 };
    Error e = value_read(db, key, &value);

    if (e == OK && (value.type == DB_LIST || value.type == DB_OBJECT)) {
        e = write_document(key, &value);
    } else if (e == OK) {
        if (value.type == DB_TEXT)
            fputs(value.text, stdout);
        else
            toml_write_simple(&value);
        putchar('\n');
    }
    value_free(&value);
    return e;
}

static int fail_write_value(const char *path, const char *key, Error e)
{
    if (e == ERROR_NOT_SUPPORTED)
        return fail(path, "TOML can't write it: it has a null, or is a list as a whole. `db list` shows it");
    return fail_key(key, e);
}

static int run_get(int count, char **args)
{
    const char *key = count > 1 ? args[1] : "";
    Database *db = open_database(args[0], OPEN_READ);

    if (!db)
        return RESULT_FAILED;

    Error e = write_value(db, key);

    res2h_db_close(db);
    return e == OK ? 0 : fail_write_value(args[0], key, e);
}

/* ---- set and remove: all or none ---- */

/* Saves, or forgets all after an error. */
static int save(Database *db, const char *path)
{
    Error e = res2h_flush(HANDLE(db), NULL);

    if (e == OK)
        return 0;
    res2h_db_undo(db); /* or the close would try again */
    fprintf(stderr, "db: %s: nothing was changed: %s\n", path, res2h_error_text(e));
    return RESULT_FAILED;
}

static int set_word(Database *db, const char *key, const char *word)
{
    const char *wanted;
    Error e = *key ? value_set_word(db, key, word, &wanted) : ERROR_BAD_REQUEST;

    if (e == OK)
        return 0;
    if (e == ERROR_BAD_REQUEST)
        return fail_key(key, e);
    if (e == ERROR_NOT_FOUND)
        return fail(key, "what it would be inside of isn't there");
    if (e == ERROR_WRONG_TYPE && wanted) {
        fprintf(stderr, "db: %s is %s\n", key, wanted);
        return RESULT_FAILED;
    }
    return fail(key, res2h_error_text(e));
}

static int run_set(int count, char **args)
{
    Database *db = open_database(args[0], OPEN_WRITE);
    int result = 0;

    if (!db)
        return RESULT_FAILED;
    for (int i = 1; result == 0 && i < count; i += 2)
        result = set_word(db, args[i], args[i + 1]);
    if (result == 0)
        result = save(db, args[0]);
    else
        res2h_db_undo(db);
    res2h_db_close(db);
    return result;
}

static bool is_folder(const char *word)
{
    char path[PATH_SIZE];
    B2hFolder *folder;

    if (b2h_program_full_path(word, path, PATH_SIZE) != OK || b2h_folder_open(path, &folder) != OK)
        return false;
    b2h_folder_close(folder);
    return true;
}

static int run_remove(int count, char **args)
{
    if (is_folder(args[0]))
        return fail(args[0], "is a folder, use rm");

    Database *db = open_database(args[0], OPEN_WRITE);
    int result = 0;

    if (!db)
        return RESULT_FAILED;
    for (int i = 1; result == 0 && i < count; i++) {
        Error e = *args[i] ? res2h_db_remove(db, args[i]) : ERROR_BAD_REQUEST;

        if (e != OK)
            result = fail_key(args[i], e);
    }
    if (result == 0)
        result = save(db, args[0]);
    else
        res2h_db_undo(db);
    res2h_db_close(db);
    return result;
}

/* ---- watch ---- */

typedef struct {
    Database *db, *folder; /* the folder that the database is in; NULL if it tells nothing */
    Stream *changes, *folder_changes;
} Watch;

/* Who watches a file hears nothing when it is removed, or when another takes its name: only its folder tells. */
static void watch_folder(const char *word, Watch *watch)
{
    char path[PATH_SIZE], key[2 * NAME_SIZE], *to = key;
    char *slash;

    if (!full_path(word, path) || !(slash = strrchr(path, '/')) || !slash[1] || strlen(slash + 1) >= NAME_SIZE)
        return;
    for (const char *from = slash + 1; *from; from++) {
        if (*from == '~')
            *to++ = '~';
        *to++ = *from == '~' ? '0' : *from;
    }
    *to = '\0';
    slash[slash == path] = '\0'; /* "/" stays */
    if (res2h_db_open(path, OPEN_READ, &watch->folder, NULL, OPEN_LIMIT_MS) != OK) {
        watch->folder = NULL;
    } else if (res2h_db_subscribe(watch->folder, key, &watch->folder_changes) != OK) {
        res2h_db_close(watch->folder);
        watch->folder = NULL;
    }
}

/* Opens what the path is now, in place of what it was. Returns a result, after saying what is wrong. */
static int watch_open(const char *word, const char *key, Watch *watch)
{
    Database *db = open_database(word, OPEN_READ);
    Stream *changes;

    if (!db)
        return RESULT_FAILED;

    Error e = res2h_db_subscribe(db, key, &changes);

    if (e != OK) {
        res2h_db_close(db);
        return fail_key(key, e);
    }
    if (watch->db) { /* only now: with a file's last close, its folder tells of a change again */
        res2h_stream_close(watch->changes);
        res2h_db_close(watch->db);
    }
    watch->db = db;
    watch->changes = changes;
    return 0;
}

static int watch_show(const char *word, const char *key, Watch *watch)
{
    Error e = write_value(watch->db, key);

    if (e == ERROR_NOT_FOUND)
        printf("%s: not there\n", key);
    else if (e != OK)
        return fail_write_value(word, key, e);
    return fflush(stdout) == 0 && !ferror(stdout) ? 0 : RESULT_FAILED; /* `main` says why */
}

/* Waits for a change, and takes what tells of it, so that several that came together show once. */
static Error watch_wait(Watch *watch, bool *open_again)
{
    Wait waits[] = { { .handle = HANDLE(watch->changes), .wanted = WAIT_READ },
                     { .wanted = WAIT_READ } };

    if (watch->folder)
        waits[1].handle = HANDLE(watch->folder_changes);

    Error e = res2h_wait(waits, watch->folder ? 2 : 1, FOREVER);

    if (e == OK && waits[0].ready)
        e = res2h_stream_read(watch->changes, NULL, 0, NULL, 0);
    *open_again = e == OK && watch->folder && waits[1].ready;
    if (*open_again)
        e = res2h_stream_read(watch->folder_changes, NULL, 0, NULL, 0);
    return e;
}

static int run_watch(int count, char **args)
{
    const char *key = count > 1 ? args[1] : "";
    Watch watch = { 0 };

    watch_folder(args[0], &watch); /* first, so that nothing is missed */

    int result = watch_open(args[0], key, &watch);

    if (result == 0)
        result = watch_show(args[0], key, &watch);
    while (result == 0) {
        bool open_again;
        Error e = watch_wait(&watch, &open_again);

        if (e != OK)
            return fail(args[0], res2h_error_text(e));
        if (open_again)
            result = watch_open(args[0], key, &watch);
        if (result == 0) {
            putchar('\n');
            result = watch_show(args[0], key, &watch);
        }
    }
    return result; /* the end of the program closes all */
}

/* ---- The command line ---- */

#define ANY 1000000

static const Command commands[] = {
    { "list", "PATH [KEY]", 1, 2, run_list },
    { "get", "PATH [KEY]", 1, 2, run_get },
    { "set", "PATH KEY VALUE [KEY VALUE]...", 3, ANY, run_set },
    { "remove", "PATH KEY...", 2, ANY, run_remove },
    { "watch", "PATH [KEY]", 1, 2, run_watch },
};
#define COMMANDS (sizeof commands / sizeof *commands)

/* Of one command, or of all with NULL. */
static int usage(const Command *only)
{
    const char *start = "usage:";

    for (size_t i = 0; i < COMMANDS; i++) {
        if (only && only != &commands[i])
            continue;
        fprintf(stderr, "%s db %s %s\n", start, commands[i].name, commands[i].usage);
        start = "      ";
    }
    return RESULT_USAGE;
}

int main(int count, char **args)
{
    const Command *command = NULL;

    for (size_t i = 0; count > 1 && i < COMMANDS; i++)
        if (strcmp(args[1], commands[i].name) == 0)
            command = &commands[i];
    if (!command)
        return usage(NULL);
    count -= 2;
    if (count < command->least || count > command->most)
        return usage(command);
    if (command->run == run_set && count % 2 == 0) {
        fputs("db: a key without a value. A text with spaces goes between quotes\n", stderr);
        return usage(command);
    }

    int result = command->run(count, args + 2);

    if (fflush(stdout) != 0 || ferror(stdout)) {
        if (errno != EPIPE) /* who read it had enough */
            fprintf(stderr, "db: the output: %s\n", strerror(errno));
        return RESULT_FAILED;
    }
    return result;
}
