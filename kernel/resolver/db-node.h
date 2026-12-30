/* The values of a database in memory, as a tree. Only for db-memory.c and the text formats; it has no
 * lock. Nothing here is recursive, since the threads' stacks are small.
 * Full description: doc/internals/database.md */
#ifndef DB_NODE_H
#define DB_NODE_H

#include "resolver/db-value.h"

/* How deep values can be; the root is at level 0. */
#define DB_LEVELS 32

/* The largest text of a database, read or written. */
#define DB_TEXT_MAX (1024 * 1024)

typedef struct Node Node;
typedef struct NodeTable NodeTable;

/* One value, with all that is inside it. */
struct Node {
    char *name;    /* NULL in a list, and in the root */
    char *comment; /* almost always NULL */
    DbType type;
    union {
        bool boolean;
        int64_t integer;
        double decimal;
        char *text;
        struct { /* DB_LIST and DB_OBJECT */
            Node **items; /* in order */
            size_t count, capacity;
            NodeTable *table; /* finds the names of a large object */
        };
    };
};

/* Refuses memory when less than keep_free would be left. Start with { .keep_free = ... }. */
typedef struct {
    size_t keep_free;
    size_t taken; /* since it last looked at how much is free */
    bool looked;
} NodeLimit;

/* In all of these, limit can be NULL, and NULL or false is for no memory. */

/* An empty text is NULL until somebody sets it. */
Node *node_create(NodeLimit *limit, DbType type);

/* A copy of a text, with a final zero. To be freed, or given to a node. */
char *node_text(NodeLimit *limit, const char *text, size_t size);

/* Memory for a text, not filled in. */
void *node_memory(NodeLimit *limit, size_t size);

/* With its name and comment, and all that is inside it. */
Node *node_copy(const Node *node);

/* The same, but the items are those of the original, not copies. */
Node *node_copy_top(const Node *node);

/* With all that is inside it. Can be NULL. */
void node_free(Node *node);

static inline bool node_has_items(const Node *node)
{
    return node->type == DB_LIST || node->type == DB_OBJECT;
}

/* The position of this name in an object, or its count if it isn't there. */
size_t node_find(const Node *object, const char *name);

/* Where the name in a key is, in a list too, where it is a number or "-". The count: it isn't there, but can
 * be added. NODE_NOWHERE: it can't. */
#define NODE_NOWHERE SIZE_MAX
size_t node_position(const Node *parent, const char *name);

/* At the end. The item has its name already, if it is for an object, which doesn't have that name. */
bool node_add(NodeLimit *limit, Node *parent, Node *item);

/* Before the item that is at this position of a list. */
bool node_insert(Node *list, size_t position, Node *item);

/* Takes an item out, without freeing it. The later ones move down. */
Node *node_take(Node *parent, size_t position);

/* How many levels are inside it: 0 if none. */
int node_height(const Node *node);

#endif
