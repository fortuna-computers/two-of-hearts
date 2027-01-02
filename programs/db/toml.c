/* A database, or a part of it, as TOML. Comments aren't kept. The kernel has its own writer, which needs its tree and
 * its memory, so it isn't for programs. */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "db.h"

#define LEVELS 40 /* a database has at most 32 */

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
