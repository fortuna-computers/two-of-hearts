/* A database, or a part of it, as TOML. Comments aren't kept. The kernel has its own writer, which needs its tree and
 * its memory, so it isn't for programs. */
#define _GNU_SOURCE /* strdup */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell.h"

#define LEVELS 40 /* a database has at most 32 */
#define TEXT_FIRST 256

/* ---- Reading ---- */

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

Error value_load(Database *db, const char *inside, Value *value)
{
    Keys *keys;
    Error e = res2h_db_keys_start(db, inside, &keys);

    if (e != OK)
        return e;
    e = load_keys(keys, value, 0);
    res2h_db_keys_end(keys);
    return e;
}

void value_free(Value *value)
{
    for (size_t i = 0; i < value->count; i++)
        value_free(&value->items[i]);
    free(value->items);
    free(value->name);
    free(value->text);
}

/* ---- Writing ---- */

bool toml_can_write(const Value *value)
{
    for (size_t i = 0; i < value->count; i++)
        if (!toml_can_write(&value->items[i]))
            return false;
    return value->type != DB_NULL;
}

static void write_text(const char *text)
{
    static const char special[] = "\"\\\b\f\n\r\t", letters[] = "\"\\bfnrt";

    putchar('"');
    for (; *text; text++) {
        const char *found = strchr(special, *text);

        if (found)
            printf("\\%c", letters[found - special]);
        else if ((unsigned char)*text < ' ' || *text == 0x7f)
            printf("\\u%04x", (unsigned)(unsigned char)*text);
        else
            putchar(*text);
    }
    putchar('"');
}

static void write_key(const char *name)
{
    static const char plain[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";

    if (*name && !name[strspn(name, plain)])
        fputs(name, stdout);
    else
        write_text(name);
}

/* In the fewest digits that read back the same, and never as a whole number. */
static void write_decimal(double decimal)
{
    char text[32];

    if (!isfinite(decimal)) {
        fputs(isnan(decimal) ? "nan" : decimal > 0 ? "inf" : "-inf", stdout);
        return;
    }
    for (int digits = 15; digits <= 17; digits++) {
        snprintf(text, sizeof text, "%.*g", digits, decimal);
        if (strtod(text, NULL) == decimal)
            break;
    }
    printf("%s%s", text, strpbrk(text, ".e") ? "" : ".0");
}

void toml_write_simple(const Value *value)
{
    switch (value->type) {
    case DB_BOOL: fputs(value->boolean ? "true" : "false", stdout); break;
    case DB_INT: printf("%" PRId64, value->integer); break;
    case DB_DECIMAL: write_decimal(value->decimal); break;
    case DB_TEXT: write_text(value->text); break;
    default: fputs("null", stdout); break;
    }
}

/* All in one line. */
static void write_value(const Value *value)
{
    bool list = value->type == DB_LIST;

    if (!list && value->type != DB_OBJECT) {
        toml_write_simple(value);
        return;
    }
    fputs(list ? "[" : value->count ? "{ " : "{", stdout);
    for (size_t i = 0; i < value->count; i++) {
        if (i > 0)
            fputs(", ", stdout);
        if (!list) {
            write_key(value->items[i].name);
            fputs(" = ", stdout);
        }
        write_value(&value->items[i]);
    }
    fputs(list ? "]" : value->count ? " }" : "}", stdout);
}

/* Is it written with headers, [a] or [[a]]? */
static bool is_part(const Value *value)
{
    if (value->type != DB_LIST)
        return value->type == DB_OBJECT;
    for (size_t i = 0; i < value->count; i++)
        if (value->items[i].type != DB_OBJECT)
            return false;
    return value->count > 0;
}

typedef struct {
    const char *names[LEVELS]; /* from the root to the table */
    int count;
    bool written; /* something was, so a header has an empty line before it */
} Table;

static void write_header(Table *table, bool item)
{
    printf("%s%s", table->written ? "\n" : "", item ? "[[" : "[");
    for (int i = 0; i < table->count; i++) {
        if (i > 0)
            putchar('.');
        write_key(table->names[i]);
    }
    puts(item ? "]]" : "]");
    table->written = true;
}

static void write_table(Table *table, const Value *object)
{
    for (size_t i = 0; i < object->count; i++) {
        const Value *item = &object->items[i];

        if (is_part(item))
            continue;
        write_key(item->name);
        fputs(" = ", stdout);
        write_value(item);
        putchar('\n');
        table->written = true;
    }
    for (size_t i = 0; i < object->count; i++) {
        const Value *item = &object->items[i];

        if (!is_part(item))
            continue;
        table->names[table->count++] = item->name;
        if (item->type == DB_LIST) {
            for (size_t n = 0; n < item->count; n++) {
                write_header(table, true);
                write_table(table, &item->items[n]);
            }
        } else {
            bool needs = item->count == 0;

            for (size_t n = 0; n < item->count; n++)
                needs = needs || !is_part(&item->items[n]); /* otherwise the parts inside define it */
            if (needs)
                write_header(table, false);
            write_table(table, item);
        }
        table->count--;
    }
}

void toml_write_document(const Value *root)
{
    Table table = { 0 };

    write_table(&table, root);
}
