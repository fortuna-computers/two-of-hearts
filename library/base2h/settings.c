/* base2h: settings. Each call opens the database of the program, and closes it. */
#include "settings.h"

#define _DEFAULT_SOURCE /* strdup isn't in standard C */

#include <stdlib.h>
#include <string.h>

#include "../res2h/res2h.h"
#include "folder-key.h"
#include "log.h"

#define FOLDER "/settings/"

/* "." and ".." would lead out of the folder, since a path is cleaned before it is read. */
static bool name_ok(const char *program)
{
    return program && *program && !strchr(program, '/') && strcmp(program, ".") != 0 && strcmp(program, "..") != 0;
}

static Error open_settings(const char *program, unsigned how, Database **settings)
{
    char path[FOLDER_PATH_SIZE] = FOLDER;

    *settings = NULL;
    if (!name_ok(program) || strlen(program) >= sizeof path - strlen(FOLDER))
        return ERROR_FILE_BAD_NAME;
    strcat(path, program);
    return res2h_db_open(path, how, settings, NULL, FOREVER);
}

/* ---- Reading ---- */

static void log_ignored(const char *program, const char *name, const char *why)
{
    log_line("settings: " FOLDER, program, " ", name, ": ", why, (char *)NULL);
}

/* The database to read from, or NULL: then the default comes. */
static Database *open_to_read(const char *program, const char *name)
{
    Database *settings;

    if (!name_ok(program))
        return NULL;

    Error e = open_settings(program, OPEN_READ, &settings);

    if (e != OK)
        log_ignored(program, name, res2h_error_text(e));
    return settings;
}

/* After reading: closes, and tells in the log why there is no value, unless there is none. True: there is one. */
static bool was_read(Database *settings, const char *program, const char *name, Error e)
{
    res2h_db_close(settings); /* nothing to save */
    if (e != OK && e != ERROR_NOT_FOUND)
        log_ignored(program, name, e == ERROR_BAD_REQUEST ? "its text is too long" : res2h_error_text(e));
    return e == OK;
}

int64_t b2h_settings_get_int(const char *program, const char *name, int64_t otherwise)
{
    Database *settings = open_to_read(program, name);
    int64_t value;

    if (!settings)
        return otherwise;

    Error e = res2h_db_get_int(settings, name, &value);

    return was_read(settings, program, name, e) ? value : otherwise;
}

bool b2h_settings_get_bool(const char *program, const char *name, bool otherwise)
{
    Database *settings = open_to_read(program, name);
    bool value;

    if (!settings)
        return otherwise;

    Error e = res2h_db_get_bool(settings, name, &value);

    return was_read(settings, program, name, e) ? value : otherwise;
}

double b2h_settings_get_decimal(const char *program, const char *name, double otherwise)
{
    Database *settings = open_to_read(program, name);
    double value;

    if (!settings)
        return otherwise;

    Error e = res2h_db_get_decimal(settings, name, &value);

    return was_read(settings, program, name, e) ? value : otherwise;
}

/* The default, cut before the character that doesn't fit: a UTF-8 character goes on in bytes 10xxxxxx. */
static void copy_default(const char *program, const char *name, const char *otherwise, char *to, size_t size)
{
    size_t length = strlen(otherwise);

    if (length >= size) {
        log_ignored(program, name, "the default is too long, and is cut");
        length = size - 1;
        while (length > 0 && ((unsigned char)otherwise[length] & 0xc0) == 0x80)
            length--;
    }
    memmove(to, otherwise, length); /* they may be the same memory */
    to[length] = '\0';
}

void b2h_settings_get_text(const char *program, const char *name, const char *otherwise, char *to, size_t size)
{
    if (size == 0)
        return;

    Database *settings = open_to_read(program, name);

    if (settings) {
        Error e = res2h_db_get_text(settings, name, to, size, NULL);

        if (was_read(settings, program, name, e))
            return;
    }
    copy_default(program, name, otherwise, to, size);
}

/* ---- Changing ---- */

/* The objects that the key is in, such as "colors" of "colors/text". */
static Error create_parents(Database *settings, const char *name)
{
    Error e = OK;
    char *parent = strdup(name);

    if (!parent)
        return ERROR_NO_MEMORY;
    for (char *end = strchr(parent, '/'); end && e == OK; end = strchr(end + 1, '/')) {
        DbType type;

        *end = '\0';
        e = res2h_db_get_type(settings, parent, &type);
        if (e == ERROR_NOT_FOUND)
            e = res2h_db_set_empty(settings, parent, DB_OBJECT);
        *end = '/';
    }
    free(parent);
    return e;
}

static Error open_to_set(const char *program, const char *name, Database **settings)
{
    Error e = open_settings(program, OPEN_WRITE, settings);

    if (e == OK)
        e = create_parents(*settings, name);
    return e;
}

/* Saves and closes, or, after the error `e`, forgets the changes. Returns the first error. NULL: nothing was opened. */
static Error close_settings(Database *settings, Error e)
{
    if (!settings)
        return e;
    if (e != OK)
        res2h_db_undo(settings);

    Error closed = res2h_db_close(settings);

    return e != OK ? e : closed;
}

Error b2h_settings_set_int(const char *program, const char *name, int64_t value)
{
    Database *settings;
    Error e = open_to_set(program, name, &settings);

    if (e == OK)
        e = res2h_db_set_int(settings, name, value);
    return close_settings(settings, e);
}

Error b2h_settings_set_bool(const char *program, const char *name, bool value)
{
    Database *settings;
    Error e = open_to_set(program, name, &settings);

    if (e == OK)
        e = res2h_db_set_bool(settings, name, value);
    return close_settings(settings, e);
}

Error b2h_settings_set_decimal(const char *program, const char *name, double value)
{
    Database *settings;
    Error e = open_to_set(program, name, &settings);

    if (e == OK)
        e = res2h_db_set_decimal(settings, name, value);
    return close_settings(settings, e);
}

Error b2h_settings_set_text(const char *program, const char *name, const char *value)
{
    Database *settings;
    Error e = open_to_set(program, name, &settings);

    if (e == OK)
        e = res2h_db_set_text(settings, name, value);
    return close_settings(settings, e);
}

Error b2h_settings_reset(const char *program, const char *name)
{
    Database *settings;
    Error e = open_settings(program, OPEN_WRITE, &settings);

    if (e == OK) {
        e = res2h_db_remove(settings, name);
        if (e == ERROR_NOT_FOUND)
            e = OK;
    }
    return close_settings(settings, e);
}

Error b2h_settings_open(const char *program, Database **settings)
{
    return open_settings(program, OPEN_WRITE, settings);
}
