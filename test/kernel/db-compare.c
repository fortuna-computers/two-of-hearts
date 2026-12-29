/* What differs between two versions of the values: each rule, and random trees. */
#include "resolver/db-compare.h"

#include <math.h>
#include <stdlib.h>

#include "resolver/db-key.h"
#include "resolver/db-memory.h"
#include "resolver/json.h"
#include "resolver/toml.h"
#include "test.h"

#define KEEP_FREE (1024 * 1024)

/* ---- Each rule ---- */

typedef Error ReadText(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line);

static Node *read_with(ReadText *read, const char *text)
{
    Node *root = NULL;
    int line;

    CHECK(read(text, strlen(text), KEEP_FREE, &root, &line) == OK);
    if (!root)
        test_end();
    return root;
}

static void add_text(char *all, size_t size, const char *text)
{
    size_t used = strlen(all);

    snprintf(all + used, size - used, "%s", text);
}

static void describe_value(const DbValue *v, char *all, size_t size)
{
    char number[32];

    switch (v->type) {
    case DB_NULL:
        add_text(all, size, "null");
        break;
    case DB_BOOL:
        add_text(all, size, v->boolean ? "true" : "false");
        break;
    case DB_INT:
        snprintf(number, sizeof number, "%d", (int)v->integer);
        add_text(all, size, number);
        break;
    case DB_DECIMAL:
        snprintf(number, sizeof number, "%.1f", v->decimal);
        add_text(all, size, number);
        break;
    case DB_TEXT:
        add_text(all, size, v->text);
        break;
    default:
        add_text(all, size, v->type == DB_LIST ? "[]" : "{}");
    }
}

/* Such as "-a b=1 c={} #c=text ". */
static void describe(const DbChange *changes, char *all, size_t size)
{
    all[0] = '\0';
    for (const DbChange *c = changes; c && c->action; c++) {
        const DbValue *v = &c->value;

        add_text(all, size, c->action == DB_REMOVE ? "-" : c->action == DB_COMMENT ? "#" : "");
        add_text(all, size, c->key);
        if (c->action != DB_REMOVE)
            add_text(all, size, "=");
        if (c->action == DB_COMMENT)
            add_text(all, size, v->text ? v->text : "none");
        else if (c->action == DB_SET)
            describe_value(v, all, size);
        add_text(all, size, " ");
    }
}

static bool gives(ReadText *read, const char *before, const char *after, bool comments, const char *expected)
{
    Node *one = read_with(read, before), *other = read_with(read, after);
    DbChange *changes;
    char all[256];

    CHECK(db_compare(one, other, comments, &changes) == OK);
    CHECK(!changes == !*expected);
    describe(changes, all, sizeof all);
    bool same = strcmp(all, expected) == 0;
    if (!same) {
        test_print("found: ");
        test_print(all);
        test_print("\n");
    }
    db_changes_free(changes);
    node_free(one);
    node_free(other);
    return same;
}

static void test_rules(void)
{
    static const struct {
        const char *before, *after, *changes;
    } cases[] = {
        { "{}", "{}", "" },
        { "{\"a\": 1, \"b\": {\"c\": [1, \"x\", null, true]}}",
          "{\"b\": {\"c\": [1, \"x\", null, true]}, \"a\": 1}", "" }, /* the order */
        { "{\"a\": 1, \"b\": 2}", "{\"a\": 1, \"b\": 3}", "b=3 " },
        { "{\"a\": 1, \"b\": 2}", "{\"b\": 2, \"c\": 3}", "-a c=3 " },
        { "{\"a\": \"x\"}", "{\"a\": \"y\"}", "a=y " },
        { "{\"a\": \"x\"}", "{\"a\": \"\"}", "a= " },
        { "{\"a\": true}", "{\"a\": false}", "a=false " },
        { "{\"a\": 1}", "{\"a\": 1.0}", "a=1.0 " },
        { "{\"a\": 0.0}", "{\"a\": -0.0}", "a=-0.0 " },
        { "{\"a\": 1}", "{\"a\": null}", "a=null " },
        /* What is inside. */
        { "{\"o\": {\"a\": 1, \"p\": {\"b\": 2}}}", "{\"o\": {\"a\": 1, \"p\": {\"b\": 3}}}", "o/p/b=3 " },
        { "{}", "{\"o\": {\"a\": 1, \"l\": [2, {}]}}", "o={} o/a=1 o/l=[] o/l/0=2 o/l/1={} " },
        { "{\"o\": {\"a\": 1}}", "{}", "-o " },
        { "{\"o\": {\"a\": 1}}", "{\"o\": {}}", "-o/a " },
        { "{\"o\": {\"0\": 1}}", "{\"o\": [1]}", "o=[] o/0=1 " },
        { "{\"o\": [1]}", "{\"o\": 1}", "o=1 " },
        { "{\"a/b\": 1, \"~\": 1, \"\": {}}", "{\"a/b\": 2, \"\": {\"\": 1}}", "-~0 a~1b=2 ~2/~2=1 " },
        /* Lists. */
        { "{\"l\": [1, 2, 3]}", "{\"l\": [1, 5, 3, 4, 6]}", "l/1=5 l/3=4 l/4=6 " },
        { "{\"l\": [1, 2, 3, 4]}", "{\"l\": [1, 5]}", "-l/3 -l/2 l/1=5 " },
        { "{\"l\": [{\"a\": 1}, {\"a\": 2}]}", "{\"l\": [{\"a\": 2}]}", "-l/1 l/0/a=2 " },
        /* Other roots. */
        { "[1, 2]", "[1]", "-1 " },
        { "1", "2", "=2 " },
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        CHECK(gives(json_read, cases[i].before, cases[i].after, true, cases[i].changes));

    CHECK(gives(toml_read, "a = nan\nb = inf\n", "a = nan\nb = -inf\n", true, "b=-inf "));
}

static void test_comments(void)
{
    CHECK(gives(toml_read, "# x\na = 1\n", "# y\na = 1\n", true, "#a=y "));
    CHECK(gives(toml_read, "# x\na = 1\n", "# y\na = 1\n", false, ""));
    CHECK(gives(toml_read, "# x\na = 1\n", "a = 2\n", true, "a=2 #a=none "));
    CHECK(gives(toml_read, "# x\na = 1\n", "# x\na = 2\n", true, "a=2 ")); /* it stays */
    CHECK(gives(toml_read, "a = 1\n", "#\na = 1\n", true, ""));            /* an empty one */
    CHECK(gives(toml_read, "", "# x\n[a]\n# y\nb = 1\n# all\n", true, "#=all a={} #a=x a/b=1 #a/b=y "));
    CHECK(gives(toml_read, "", "# x\na = 1\n", false, "a=1 "));
}

static void test_other_roots(void)
{
    static const char *const roots[] = { "{}", "[]", "1", "1.0", "\"\"", "null", "true" };
    enum { COUNT = sizeof roots / sizeof roots[0] };

    for (int i = 0; i < COUNT; i++)
        for (int j = 0; j < COUNT; j++) {
            Node *one = read_with(json_read, roots[i]), *other = read_with(json_read, roots[j]);
            DbChange *changes = (DbChange *)roots;

            CHECK(db_compare(one, other, true, &changes) == (i == j ? OK : ERROR_NOT_SUPPORTED));
            CHECK(!changes);
            node_free(one);
            node_free(other);
        }
}

/* As deep as values can be. */
static void test_levels(void)
{
    char before[8 * DB_LEVELS] = "", after[8 * DB_LEVELS] = "", key[2 * DB_LEVELS + 1] = "", expected[80];

    for (int i = 0; i < DB_LEVELS; i++) {
        add_text(before, sizeof before, "{\"a\":");
        add_text(after, sizeof after, "{\"a\":");
        add_text(key, sizeof key, i ? "/a" : "a");
    }
    add_text(before, sizeof before, "1");
    add_text(after, sizeof after, "[]");
    for (int i = 0; i < DB_LEVELS; i++) {
        add_text(before, sizeof before, "}");
        add_text(after, sizeof after, "}");
    }
    snprintf(expected, sizeof expected, "%s=[] ", key);
    CHECK(gives(json_read, before, after, true, expected));
}

/* ---- Random trees ---- */

static uint32_t state = 12345;

static unsigned pick(unsigned count)
{
    state = state * 1664525u + 1013904223u;
    return (state >> 16) % count;
}

static void name_it(Node *node)
{
    static const char *const names[] = { "a", "b", "c", "d/e", "~", "", "0", "1", "-" };
    const char *name = names[pick(sizeof names / sizeof names[0])];

    node->name = node_text(NULL, name, strlen(name));
}

static Node *random_node(int level);

static void add_items(Node *node, int level)
{
    for (unsigned count = pick(5); count > 0; count--) {
        Node *item = random_node(level + 1);

        if (node->type == DB_OBJECT)
            name_it(item);
        if (node->type == DB_OBJECT && node_find(node, item->name) < node->count)
            node_free(item);
        else
            CHECK(node_add(NULL, node, item));
    }
}

static Node *random_node(int level)
{
    static const DbType types[] = { DB_NULL, DB_BOOL, DB_INT, DB_DECIMAL, DB_TEXT,
                                    DB_LIST, DB_LIST, DB_OBJECT, DB_OBJECT };
    Node *node = node_create(NULL, level == 0 ? DB_OBJECT : types[pick(level < 4 ? 9 : 5)]);

    if (node->type == DB_BOOL)
        node->boolean = pick(2);
    else if (node->type == DB_INT)
        node->integer = pick(3);
    else if (node->type == DB_DECIMAL)
        node->decimal = pick(3) ? pick(3) : NAN;
    else if (node->type == DB_TEXT)
        node->text = node_text(NULL, "text", pick(3));
    else if (node->type != DB_NULL)
        add_items(node, level);
    if (pick(4) == 0)
        node->comment = node_text(NULL, "note", 1 + pick(3));
    return node;
}

/* Changes some of what is inside, at any level. */
static void edit(Node *node, int level)
{
    for (size_t i = 0; node_has_items(node) && i < node->count; i++) {
        unsigned what = pick(8);

        if (what == 0) {
            node_free(node_take(node, i--));
        } else if (what == 1) {
            Node *new = random_node(level + 1), *old = node->items[i];

            new->name = old->name;
            old->name = NULL;
            node->items[i] = new;
            node_free(old);
        } else {
            edit(node->items[i], level + 1);
        }
    }
    if (node_has_items(node) && pick(4) == 0)
        add_items(node, level);
}

static bool same_text(const char *one, const char *other)
{
    return strcmp(one ? one : "", other ? other : "") == 0;
}

/* All of it, but for the order in objects. */
static bool same_tree(const Node *one, const Node *other, bool comments)
{
    if (one->type != other->type || (comments && !same_text(one->comment, other->comment)))
        return false;
    if (!node_has_items(one))
        return one->type == DB_NULL ||
               (one->type == DB_BOOL && one->boolean == other->boolean) ||
               (one->type == DB_INT && one->integer == other->integer) ||
               (one->type == DB_DECIMAL && (one->decimal == other->decimal ||
                                            (isnan(one->decimal) && isnan(other->decimal)))) ||
               (one->type == DB_TEXT && same_text(one->text, other->text));
    if (one->count != other->count)
        return false;
    for (size_t i = 0; i < one->count; i++) {
        size_t at = one->type == DB_LIST ? i : node_find(other, one->items[i]->name);

        if (at == other->count || !same_tree(one->items[i], other->items[at], comments))
            return false;
    }
    return true;
}

static void test_random(void)
{
    static const DbChange nothing = { 0 };
    int changed = 0, wrong = 0;

    for (int i = 0; i < 2000; i++) {
        bool comments = i % 3 > 0;
        Node *before = random_node(0), *after = i % 2 ? node_copy(before) : random_node(0), *result;
        DbChange *changes, *more;

        if (i % 2)
            edit(after, 0);
        CHECK(db_compare(before, after, comments, &changes) == OK);
        changed += changes != NULL;
        MemoryDatabase *db = db_memory_create(before);
        CHECK(db_memory_update(db, changes ? changes : &nothing) == OK);
        CHECK(db_memory_prepare(db, &nothing, &result) == OK);
        wrong += !same_tree(result, after, comments);
        CHECK(db_compare(result, after, comments, &more) == OK && !more);
        db_memory_drop(db, result);
        db_memory_free(db);
        db_changes_free(changes);
        node_free(after);
    }
    CHECK(wrong == 0 && changed > 1500);
}

void kernel_main(void)
{
    test_rules();
    test_comments();
    test_other_roots();
    test_levels();
    size_t before = mem_free_size();
    test_random();
    CHECK(mem_free_size() + 4096 > before);
    test_end();
}
