#include "resolver/db-node.h"

#include <string.h>

#include "platform.h"

/* How much is taken between two looks at the free memory, which are slow on the Nano. */
#define LOOK_EVERY (64 * 1024)

/* An object with more names has a table. */
#define TABLE_FROM 32

/* A table of hashes with open addressing. */
enum { SLOT_FREE, SLOT_REMOVED, SLOT_FIRST }; /* SLOT_FIRST + n: the item n */
struct NodeTable {
    size_t size; /* a power of 2 */
    size_t used; /* the slots that aren't SLOT_FREE */
    uint32_t slots[];
};

/* ---- Memory ---- */

void *node_memory(NodeLimit *limit, size_t size)
{
    if (limit) {
        limit->taken += size;
        if (!limit->looked || limit->taken >= LOOK_EVERY) {
            size_t free = mem_free_size();

            if (free < size || free - size < limit->keep_free)
                return NULL;
            limit->looked = true;
            limit->taken = 0;
        }
    }
    return mem_alloc(size);
}

char *node_text(NodeLimit *limit, const char *text, size_t size)
{
    char *copy = node_memory(limit, size + 1);

    if (copy) {
        memcpy(copy, text, size);
        copy[size] = '\0';
    }
    return copy;
}

Node *node_create(NodeLimit *limit, DbType type)
{
    Node *node = node_memory(limit, sizeof *node);

    if (node) {
        memset(node, 0, sizeof *node);
        node->type = type;
    }
    return node;
}

static void free_one(Node *node)
{
    mem_free(node->name);
    mem_free(node->comment);
    if (node->type == DB_TEXT)
        mem_free(node->text);
    if (node_has_items(node)) {
        mem_free(node->items);
        mem_free(node->table);
    }
    mem_free(node);
}

void node_free(Node *node)
{
    Node *path[DB_LEVELS + 1];
    int level = 0;

    if (!node)
        return;
    path[0] = node;
    while (level >= 0) {
        node = path[level];
        if (node_has_items(node) && node->count > 0) {
            path[++level] = node->items[--node->count];
        } else {
            free_one(node);
            level--;
        }
    }
}

/* ---- Copies ---- */

static bool copy_text(char **to, const char *from)
{
    return !from || (*to = node_text(NULL, from, strlen(from)));
}

/* Without its items, but with room for them. */
static Node *copy_one(const Node *node)
{
    Node *copy = node_create(NULL, node->type);
    bool done = copy && copy_text(&copy->name, node->name) &&
                copy_text(&copy->comment, node->comment);

    if (done && node->type == DB_TEXT) {
        done = copy_text(&copy->text, node->text);
    } else if (done && node_has_items(node)) {
        if (node->count > 0) {
            copy->items = mem_alloc(node->count * sizeof *copy->items);
            copy->capacity = node->count;
            done = copy->items;
        }
    } else if (done && node->type == DB_BOOL) {
        copy->boolean = node->boolean;
    } else if (done && node->type == DB_INT) {
        copy->integer = node->integer;
    } else if (done && node->type == DB_DECIMAL) {
        copy->decimal = node->decimal;
    }
    if (!done)
        node_free(copy);
    return done ? copy : NULL;
}

Node *node_copy(const Node *node)
{
    const Node *from[DB_LEVELS + 1];
    Node *to[DB_LEVELS + 1];
    int level = 0;

    from[0] = node;
    to[0] = copy_one(node);
    if (!to[0])
        return NULL;
    while (level >= 0) {
        if (!node_has_items(to[level]) || to[level]->count == from[level]->count) {
            level--;
            continue;
        }
        const Node *item = from[level]->items[to[level]->count];
        Node *copy = copy_one(item);

        if (!copy || !node_add(NULL, to[level], copy)) {
            node_free(copy);
            node_free(to[0]);
            return NULL;
        }
        level++;
        from[level] = item;
        to[level] = copy;
    }
    return to[0];
}

Node *node_copy_top(const Node *node)
{
    Node *copy = copy_one(node);

    if (!copy || !node_has_items(node))
        return copy;
    if (node->table) {
        size_t size = sizeof *node->table + node->table->size * sizeof node->table->slots[0];

        copy->table = mem_alloc(size);
        if (!copy->table) {
            node_free(copy);
            return NULL;
        }
        memcpy(copy->table, node->table, size);
    }
    if (node->count > 0)
        memcpy(copy->items, node->items, node->count * sizeof *node->items);
    copy->count = node->count;
    return copy;
}

/* ---- Names ---- */

/* FNV-1a. */
static uint32_t hash_of(const char *name)
{
    uint32_t hash = 2166136261u;

    for (; *name; name++)
        hash = (hash ^ (unsigned char)*name) * 16777619u;
    return hash;
}

size_t node_find(const Node *object, const char *name)
{
    const NodeTable *table = object->table;

    if (!table) {
        size_t at = 0;

        while (at < object->count && strcmp(object->items[at]->name, name) != 0)
            at++;
        return at;
    }
    for (size_t at = hash_of(name);; at++) {
        uint32_t slot = table->slots[at & (table->size - 1)];

        if (slot == SLOT_FREE)
            return object->count;
        if (slot >= SLOT_FIRST && strcmp(object->items[slot - SLOT_FIRST]->name, name) == 0)
            return slot - SLOT_FIRST;
    }
}

/* In its shortest form; "-" is the one after the last. */
static size_t list_position(const Node *list, const char *name)
{
    size_t position = 0;

    if (strcmp(name, "-") == 0)
        return list->count;
    if (!*name || (name[0] == '0' && name[1]))
        return NODE_NOWHERE;
    for (; *name; name++) {
        if (*name < '0' || *name > '9')
            return NODE_NOWHERE;
        position = position * 10 + (size_t)(*name - '0');
        if (position > list->count)
            return NODE_NOWHERE;
    }
    return position;
}

size_t node_position(const Node *parent, const char *name)
{
    return parent->type == DB_LIST ? list_position(parent, name) : node_find(parent, name);
}

/* There is always a free slot. */
static void add_to_table(NodeTable *table, const char *name, size_t position)
{
    size_t at = hash_of(name);

    while (table->slots[at & (table->size - 1)] != SLOT_FREE)
        at++;
    table->slots[at & (table->size - 1)] = (uint32_t)position + SLOT_FIRST;
    table->used++;
}

/* A table with room for one more name, if the object needs it. */
static bool make_table_room(NodeLimit *limit, Node *object)
{
    NodeTable *table = object->table;
    size_t size = 4 * TABLE_FROM;

    if (object->count < TABLE_FROM || (table && (table->used + 1) * 4 <= table->size * 3))
        return true;
    while (size < object->count * 2 + 2)
        size *= 2;
    table = node_memory(limit, sizeof *table + size * sizeof table->slots[0]);
    if (!table)
        return false;
    memset(table, 0, sizeof *table + size * sizeof table->slots[0]);
    table->size = size;
    for (size_t i = 0; i < object->count; i++)
        add_to_table(table, object->items[i]->name, i);
    mem_free(object->table);
    object->table = table;
    return true;
}

static void take_from_table(NodeTable *table, size_t position)
{
    uint32_t taken = (uint32_t)position + SLOT_FIRST;

    for (size_t i = 0; i < table->size; i++)
        if (table->slots[i] == taken)
            table->slots[i] = SLOT_REMOVED;
        else if (table->slots[i] > taken)
            table->slots[i]--;
}

/* ---- Items ---- */

static bool make_room(NodeLimit *limit, Node *parent)
{
    if (parent->count < parent->capacity)
        return true;
    size_t capacity = parent->capacity ? parent->capacity * 2 : 4;
    Node **items = node_memory(limit, capacity * sizeof *items);

    if (!items)
        return false;
    if (parent->count > 0)
        memcpy(items, parent->items, parent->count * sizeof *items);
    mem_free(parent->items);
    parent->items = items;
    parent->capacity = capacity;
    return true;
}

bool node_add(NodeLimit *limit, Node *parent, Node *item)
{
    if (!make_room(limit, parent) ||
        (parent->type == DB_OBJECT && !make_table_room(limit, parent)))
        return false;
    if (parent->table)
        add_to_table(parent->table, item->name, parent->count);
    parent->items[parent->count++] = item;
    return true;
}

bool node_insert(Node *list, size_t position, Node *item)
{
    if (!make_room(NULL, list))
        return false;
    memmove(list->items + position + 1, list->items + position,
            (list->count - position) * sizeof *list->items);
    list->items[position] = item;
    list->count++;
    return true;
}

Node *node_take(Node *parent, size_t position)
{
    Node *item = parent->items[position];

    if (parent->table)
        take_from_table(parent->table, position);
    parent->count--;
    memmove(parent->items + position, parent->items + position + 1,
            (parent->count - position) * sizeof *parent->items);
    return item;
}

int node_height(const Node *node)
{
    const Node *path[DB_LEVELS + 1];
    size_t next[DB_LEVELS + 1];
    int level = 0, height = 0;

    path[0] = node;
    next[0] = 0;
    while (level >= 0) {
        if (!node_has_items(path[level]) || next[level] == path[level]->count) {
            level--;
            continue;
        }
        path[level + 1] = path[level]->items[next[level]++];
        next[++level] = 0;
        height = level > height ? level : height;
    }
    return height;
}
