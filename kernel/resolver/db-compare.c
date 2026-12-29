#include "resolver/db-compare.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "resolver/db-key.h"
#include "resolver/db-overlay.h"

/* A list or object that is being compared. */
typedef struct {
    const Node *before; /* of the same type; NULL: all that is inside is new */
    const Node *after;
    char *key;
    size_t next; /* the item of `after` that is next */
} Level;

typedef struct {
    ChangeList changes;
    bool comments;
    Level levels[DB_LEVELS + 1];
    int count;
} Compare;

/* ---- One value ---- */

static bool same_decimal(double one, double other)
{
    /* By their bits: 0.0 and -0.0 are written in different ways. */
    return (isnan(one) && isnan(other)) || memcmp(&one, &other, sizeof one) == 0;
}

/* Of a list or object, only the type. */
static bool same_value(const Node *one, const Node *other)
{
    if (one->type != other->type)
        return false;
    switch (one->type) {
    case DB_BOOL:
        return one->boolean == other->boolean;
    case DB_INT:
        return one->integer == other->integer;
    case DB_DECIMAL:
        return same_decimal(one->decimal, other->decimal);
    case DB_TEXT:
        return strcmp(one->text ? one->text : "", other->text ? other->text : "") == 0;
    default:
        return true;
    }
}

static Error add_set(Compare *c, const Node *node, const char *key)
{
    DbChange change = { .action = DB_SET, .key = key, .value.type = node->type };

    if (node->type == DB_BOOL)
        change.value.boolean = node->boolean;
    else if (node->type == DB_INT)
        change.value.integer = node->integer;
    else if (node->type == DB_DECIMAL)
        change.value.decimal = node->decimal;
    else if (node->type == DB_TEXT)
        change.value.text = node->text ? node->text : "";
    return changes_add(&c->changes, &change);
}

/* An empty comment is none. A value that is set again keeps the one it had. */
static Error compare_comments(Compare *c, const Node *before, const Node *after, const char *key)
{
    const char *old = before && before->comment ? before->comment : "";
    const char *new = after->comment ? after->comment : "";

    if (!c->comments || strcmp(old, new) == 0)
        return OK;
    return changes_add(&c->changes, &(DbChange){ .action = DB_COMMENT, .key = key,
                                                 .value.text = *new ? (char *)new : NULL });
}

/* ---- What is inside ---- */

/* NULL without memory. */
static char *key_of(const char *parent, const Node *node, size_t position)
{
    char number[24];

    if (node->type == DB_OBJECT)
        return db_key_inside(parent, node->items[position]->name);
    snprintf(number, sizeof number, "%zu", position);
    return db_key_inside(parent, number);
}

/* From the last one back, since in a list a removal moves those after it. */
static Error add_removals(Compare *c, const Node *before, const Node *after, const char *parent)
{
    Error e = OK;

    for (size_t i = before->count; i-- > 0 && e == OK;) {
        bool stays = before->type == DB_LIST
                         ? i < after->count
                         : node_find(after, before->items[i]->name) < after->count;
        if (stays)
            continue;
        char *key = key_of(parent, before, i);
        e = key ? changes_add(&c->changes, &(DbChange){ .action = DB_REMOVE, .key = key })
                : ERROR_NO_MEMORY;
        mem_free(key);
    }
    return e;
}

/* The value alone, and then its inside is the next level. Takes the key, which can be NULL for no
 * memory. */
static Error compare_node(Compare *c, const Node *before, const Node *after, char *key)
{
    bool has_inside = before && before->type == after->type;
    Error e = key ? OK : ERROR_NO_MEMORY;

    if (e == OK && (!before || !same_value(before, after)))
        e = add_set(c, after, key);
    if (e == OK)
        e = compare_comments(c, before, after, key);
    if (e != OK || !node_has_items(after)) {
        mem_free(key);
        return e;
    }
    c->levels[c->count++] = (Level){ .before = has_inside ? before : NULL, .after = after,
                                     .key = key };
    return has_inside ? add_removals(c, before, after, key) : OK;
}

static const Node *item_before(const Level *level)
{
    const Node *before = level->before;

    if (!before)
        return NULL;
    size_t position = before->type == DB_LIST
                          ? level->next
                          : node_find(before, level->after->items[level->next]->name);
    return position < before->count ? before->items[position] : NULL;
}

static Error compare_all(Compare *c, const Node *before, const Node *after)
{
    Error e = compare_node(c, before, after, node_text(NULL, "", 0));

    while (e == OK && c->count > 0) {
        Level *level = &c->levels[c->count - 1];

        if (level->next == level->after->count) {
            mem_free(level->key);
            c->count--;
            continue;
        }
        const Node *item = level->after->items[level->next], *old = item_before(level);
        char *key = key_of(level->key, level->after, level->next);
        level->next++;
        e = compare_node(c, old, item, key);
    }
    while (c->count > 0)
        mem_free(c->levels[--c->count].key);
    return e;
}

Error db_compare(const Node *before, const Node *after, bool comments, DbChange **changes)
{
    *changes = NULL;
    if (before->type != after->type)
        return ERROR_NOT_SUPPORTED;
    Compare c = { .comments = comments };
    Error e = compare_all(&c, before, after);
    if (e == OK)
        *changes = c.changes.items;
    else
        changes_free(&c.changes);
    return e;
}

void db_changes_free(DbChange *changes)
{
    ChangeList list = { .items = changes };

    while (changes && changes[list.count].action)
        list.count++;
    changes_free(&list);
}
