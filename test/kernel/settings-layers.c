/* The two layers of settings, only as trees: each rule of putting them together, and what each change of the
 * whole is in the user's layer. */
#include "settings/layers.h"

#include <stdlib.h>

#include "resolver/db-key.h"
#include "resolver/toml.h"
#include "test.h"

#define KEEP_FREE (1024 * 1024)

/* ---- Help ---- */

static Node *read_toml(const char *text)
{
    Node *root = NULL;
    int line;

    CHECK(toml_read(text, strlen(text), KEEP_FREE, &root, &line) == OK);
    if (!root)
        test_end();
    return root;
}

/* Is this its text? The expected one is written again, so it can have any form. */
static bool is_same(const Node *root, const char *expected)
{
    Node *other = read_toml(expected);
    char *text, *right;
    size_t size, right_size;

    CHECK(toml_write(root, &text, &size) == OK && toml_write(other, &right, &right_size) == OK);
    node_free(other);
    bool same = size == right_size && memcmp(text, right, size) == 0;
    if (!same) {
        printf("found:\n%.*s\nexpected:\n%.*s\n", (int)size, text, (int)right_size, right);
        fflush(stdout);
    }
    mem_free(text);
    mem_free(right);
    return same;
}

static bool combines(const char *defaults, const char *user, const char *expected)
{
    Node *standard = read_toml(defaults), *own = read_toml(user), *both = layers_combine(standard, own);

    CHECK(both != NULL);
    bool same = is_same(both, expected);
    node_free(standard);
    node_free(own);
    node_free(both);
    return same;
}

#define CHANGES(...) (const DbChange[]){ __VA_ARGS__, { 0 } }
#define SET(k, n) { .action = DB_SET, .key = k, .value = { .type = DB_INT, .integer = n } }
#define SET_EMPTY(k, t) { .action = DB_SET, .key = k, .value.type = t }
#define REMOVE(k) { .action = DB_REMOVE, .key = k }
#define MOVE(k, n) { .action = DB_MOVE, .key = k, .new_key = n }
#define MOVE_OVER(k, n) { .action = DB_MOVE, .key = k, .new_key = n, .replace = true }
#define COMMENT(k, t) { .action = DB_COMMENT, .key = k, .value.text = t }

/* The user's layer after these changes, and what is then seen. */
static bool becomes(const char *defaults, const char *user, const DbChange *changes, const char *new_user,
                    const char *seen)
{
    Node *standard = read_toml(defaults), *before = read_toml(user);
    MemoryDatabase *own = db_memory_create(read_toml(user));
    ChangeList list = { 0 };
    Error e = layers_translate(standard, before, changes, &list);

    if (e != OK)
        printf("error: %s\n", error_text(e));
    CHECK(e == OK && is_same(before, user));
    if (list.count > 0)
        CHECK(db_memory_update(own, list.items) == OK);
    Node *both = layers_combine(standard, db_memory_root(own));
    bool same = e == OK && is_same(db_memory_root(own), new_user) && is_same(both, seen);
    changes_free(&list);
    node_free(both);
    node_free(before);
    node_free(standard);
    db_memory_free(own);
    return same;
}

static bool does_nothing(const char *defaults, const char *user, const DbChange *changes)
{
    Node *standard = read_toml(defaults), *own = read_toml(user);
    ChangeList list = { 0 };
    Error e = layers_translate(standard, own, changes, &list);
    bool nothing = e == OK && list.count == 0;

    changes_free(&list);
    node_free(standard);
    node_free(own);
    return nothing;
}

static Error error_of(const char *defaults, const char *user, const DbChange *changes)
{
    Node *standard = read_toml(defaults), *own = read_toml(user);
    ChangeList list = { 0 };
    Error e = layers_translate(standard, own, changes, &list);

    CHECK(e == OK || (list.count == 0 && !list.items));
    CHECK(is_same(own, user) && is_same(standard, defaults));
    changes_free(&list);
    node_free(standard);
    node_free(own);
    return e;
}

/* ---- Putting them together ---- */

static void test_combining(void)
{
    CHECK(combines("", "", ""));
    CHECK(combines("a = 1\n[b]\nc = 2", "", "a = 1\n[b]\nc = 2"));
    CHECK(combines("", "a = 1\n[b]\nc = 2", "a = 1\n[b]\nc = 2"));

    /* All levels; the order of the defaults, then what is new. */
    CHECK(combines("a = 1\nb = 2\n[c]\nd = 3\ne = 4\n[c.f]\ng = 5\nh = 6\n",
                   "z = 9\nb = 20\n[c]\nx = 8\ne = 40\n[c.f]\ny = 7\ng = 50\n",
                   "a = 1\nb = 20\nz = 9\n[c]\nd = 3\ne = 40\nx = 8\n[c.f]\ng = 50\nh = 6\ny = 7\n"));

    /* Lists, and values of two types, come whole. */
    CHECK(combines("a = [1, 2, 3]", "a = [4]", "a = [4]"));
    CHECK(combines("a = [{ b = 1, c = 2 }]", "a = [{ b = 3 }]", "a = [{ b = 3 }]"));
    CHECK(combines("[a]\nb = 1", "a = 5", "a = 5"));
    CHECK(combines("a = 5", "[a]\nb = 1", "[a]\nb = 1"));
    CHECK(combines("[a]\nb = 1", "a = []", "a = []") && combines("[a]\nb = 1", "[a]", "[a]\nb = 1"));

    /* The user's comment, or else the default's. */
    CHECK(combines("# one\na = 1\n# two\nb = 2\n# three\n[c]\n# four\nd = 1\n",
                   "a = 5\n# mine\nb = 6\n[c]\nd = 2\n",
                   "# one\na = 5\n# mine\nb = 6\n# three\n[c]\n# four\nd = 2\n"));
    CHECK(combines("a = 1\n# end", "b = 1", "a = 1\nb = 1\n# end"));
    CHECK(combines("a = 1\n# end", "b = 1\n# mine", "a = 1\nb = 1\n# mine"));

    /* Many names, which have a table. */
    char defaults[1200] = "", user[1200] = "", both[2400] = "";
    for (int i = 0; i < 100; i++)
        sprintf(defaults + strlen(defaults), "d%d = 1\n", i);
    for (int i = 50; i < 100; i++)
        sprintf(user + strlen(user), "d%d = 2\n", i);
    for (int i = 0; i < 50; i++)
        sprintf(user + strlen(user), "u%d = 3\n", i);
    for (int i = 0; i < 150; i++)
        sprintf(both + strlen(both), i < 100 ? "d%d = %d\n" : "u%d = %d\n", i % 100,
                i < 50 ? 1 : i < 100 ? 2 : 3);
    CHECK(combines(defaults, user, both));
}

/* ---- Changes ---- */

static void test_setting(void)
{
    CHECK(becomes("a = 1", "", CHANGES(SET("a", 2)), "a = 2", "a = 2"));
    CHECK(becomes("a = 1", "", CHANGES(SET("a", 1)), "a = 1", "a = 1")); /* chosen, though the same */
    CHECK(becomes("a = 1", "b = 1", CHANGES(SET("c", 2)), "b = 1\nc = 2", "a = 1\nb = 1\nc = 2"));
    CHECK(becomes("# x\na = 1", "", CHANGES(SET("a", 2)), "a = 2", "# x\na = 2"));

    /* What is above comes along: objects empty, lists whole. */
    CHECK(becomes("[a]\nx = 1\n[a.b]\ny = 2\nz = 3", "", CHANGES(SET("a/b/y", 5)), "[a.b]\ny = 5",
                  "[a]\nx = 1\n[a.b]\ny = 5\nz = 3"));
    CHECK(becomes("a = [1, 2, 3]", "", CHANGES(SET("a/1", 5)), "a = [1, 5, 3]", "a = [1, 5, 3]"));
    CHECK(becomes("# x\na = [1]", "", CHANGES(SET("a/-", 5)), "a = [1, 5]", "# x\na = [1, 5]"));
    CHECK(becomes("[o]\na = [{ b = 1, c = [1, 2] }]", "", CHANGES(SET("o/a/0/c/0", 7)),
                  "[o]\na = [{ b = 1, c = [7, 2] }]", "[o]\na = [{ b = 1, c = [7, 2] }]"));

    /* An empty object shows the defaults again; an empty list has nothing. */
    CHECK(becomes("[a]\nx = 1", "[a]\nx = 2\ny = 3", CHANGES(SET_EMPTY("a", DB_OBJECT)), "[a]", "[a]\nx = 1"));
    CHECK(becomes("[a]\nx = 1", "a = 5", CHANGES(SET_EMPTY("a", DB_OBJECT)), "[a]", "[a]\nx = 1"));
    CHECK(becomes("a = 1", "a = 2\nb = 3", CHANGES(SET_EMPTY("", DB_OBJECT)), "", "a = 1"));
    CHECK(becomes("a = [1]", "", CHANGES(SET_EMPTY("a", DB_LIST)), "a = []", "a = []"));

    CHECK(error_of("a = 1", "b = 2", CHANGES(SET("x/y", 1))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = 1", "b = 2", CHANGES(SET("a/y", 1))) == ERROR_WRONG_TYPE);
    CHECK(error_of("a = 1", "b = 2", CHANGES(SET("b/y", 1))) == ERROR_WRONG_TYPE);
    CHECK(error_of("a = 1", "b = 2", CHANGES(SET("b/y/z", 1))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = [1]", "", CHANGES(SET("a/2", 1))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = [1]", "", CHANGES(SET("a//b", 1))) == ERROR_BAD_REQUEST);
    CHECK(error_of("a = [1]", "", CHANGES(SET("", 1))) == ERROR_NOT_SUPPORTED);
    CHECK(error_of("a = [1]", "", CHANGES(SET_EMPTY("", DB_LIST))) == ERROR_NOT_SUPPORTED);
    CHECK(error_of("[a]\nb = 1", "a = 5", CHANGES(SET("a/b", 1))) == ERROR_WRONG_TYPE); /* hidden */
}

static void test_removing(void)
{
    CHECK(becomes("a = 1", "a = 2", CHANGES(REMOVE("a")), "", "a = 1"));
    CHECK(becomes("", "a = 2\nb = 1", CHANGES(REMOVE("a")), "b = 1", "b = 1"));
    CHECK(becomes("[a]\nx = 1\ny = 2", "[a]\nx = 5\nz = 3", CHANGES(REMOVE("a")), "", "[a]\nx = 1\ny = 2"));
    CHECK(becomes("a = [1]", "a = 5", CHANGES(REMOVE("a")), "", "a = [1]"));
    CHECK(does_nothing("a = 1", "", CHANGES(REMOVE("a"))));
    CHECK(does_nothing("[a]\nb = 1", "[a]\nc = 2", CHANGES(REMOVE("a/b"))));

    /* Inside a list. */
    CHECK(becomes("a = [1, 2, 3]", "", CHANGES(REMOVE("a/0")), "a = [2, 3]", "a = [2, 3]"));
    CHECK(becomes("a = [1, 2, 3]", "a = [7, 8]", CHANGES(REMOVE("a/1")), "a = [7]", "a = [7]"));
    CHECK(becomes("a = [{ b = 1, c = 2 }]", "", CHANGES(REMOVE("a/0/b")), "a = [{ c = 2 }]", "a = [{ c = 2 }]"));

    CHECK(error_of("a = 1", "b = 2", CHANGES(REMOVE("c"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = 1", "b = 2", CHANGES(REMOVE("a/c"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = [1]", "", CHANGES(REMOVE("a/1"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = [1]", "", CHANGES(REMOVE("a/-"))) == ERROR_NOT_FOUND);
    CHECK(error_of("[a]\nb = 1", "a = 5", CHANGES(REMOVE("a/b"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = [1]", "", CHANGES(REMOVE(""))) == ERROR_BAD_REQUEST);
}

static void test_moving(void)
{
    /* The default stays. */
    CHECK(becomes("a = 1", "", CHANGES(MOVE("a", "b")), "b = 1", "a = 1\nb = 1"));
    CHECK(becomes("a = 1", "a = 2", CHANGES(MOVE("a", "b")), "b = 2", "a = 1\nb = 2"));
    CHECK(becomes("", "a = 2", CHANGES(MOVE("a", "b")), "b = 2", "b = 2"));

    /* What moves is what is seen, comments too. */
    CHECK(becomes("[a]\n# x\nx = 1\ny = [1, { z = 2 }]", "[a]\nx = 5\nw = 6", CHANGES(MOVE("a", "b")),
                  "[b]\n# x\nx = 5\ny = [1, { z = 2 }]\nw = 6",
                  "[a]\n# x\nx = 1\ny = [1, { z = 2 }]\n[b]\n# x\nx = 5\ny = [1, { z = 2 }]\nw = 6"));
    CHECK(becomes("[a]\nx = 1\n[b]\ny = 1", "", CHANGES(MOVE("a/x", "b/x")), "[b]\nx = 1",
                  "[a]\nx = 1\n[b]\ny = 1\nx = 1"));

    CHECK(error_of("a = 1", "b = 2", CHANGES(MOVE("b", "a"))) == ERROR_FILE_EXISTS); /* only by default */
    CHECK(error_of("a = 1", "b = 2\nc = 3", CHANGES(MOVE("b", "c"))) == ERROR_FILE_EXISTS);
    CHECK(becomes("a = 1", "b = 2", CHANGES(MOVE_OVER("b", "a")), "a = 2", "a = 2"));
    CHECK(becomes("a = 1", "b = 2\n# old\nc = 3", CHANGES(MOVE_OVER("b", "c")), "c = 2", "a = 1\nc = 2"));

    /* Inside a list, and between one and an object. */
    CHECK(becomes("a = [1, 2, 3]", "", CHANGES(MOVE("a/0", "a/2")), "a = [2, 3, 1]", "a = [2, 3, 1]"));
    CHECK(becomes("a = [1, 2, 3]", "", CHANGES(MOVE("a/2", "a/0")), "a = [3, 1, 2]", "a = [3, 1, 2]"));
    CHECK(becomes("a = [1, 2]\nb = 5", "", CHANGES(MOVE("b", "a/0")), "a = [5, 1, 2]", "a = [5, 1, 2]\nb = 5"));
    CHECK(becomes("a = [1, 2]", "b = 5", CHANGES(MOVE("b", "a/-")), "a = [1, 2, 5]", "a = [1, 2, 5]"));
    CHECK(becomes("a = [1, 2]", "", CHANGES(MOVE("a/0", "b")), "a = [2]\nb = 1", "a = [2]\nb = 1"));
    CHECK(becomes("a = [[1, 2], [3]]", "", CHANGES(MOVE("a/0/0", "a/1/0")), "a = [[2], [1, 3]]",
                  "a = [[2], [1, 3]]"));
    /* The new key counts after the value was taken out. */
    CHECK(becomes("a = [5, [3]]", "", CHANGES(MOVE("a/0", "b"), MOVE("b", "a/0/1")), "a = [[3, 5]]",
                  "a = [[3, 5]]"));
    CHECK(becomes("a = [[1], [2], [3]]", "", CHANGES(MOVE("a/0", "a/1/0")), "a = [[2], [[1], 3]]",
                  "a = [[2], [[1], 3]]"));

    CHECK(does_nothing("a = 1", "", CHANGES(MOVE("a", "a"))));
    CHECK(error_of("a = 1", "", CHANGES(MOVE("x", "x"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = 1", "", CHANGES(MOVE("x", "y"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = 1", "", CHANGES(MOVE("a", "x/y"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = 1\nb = 1", "", CHANGES(MOVE("a", "b/y"))) == ERROR_WRONG_TYPE);
    CHECK(error_of("a = [1]\nb = 1", "", CHANGES(MOVE("b", "a/2"))) == ERROR_NOT_FOUND);
    CHECK(error_of("[a]\nb = 1", "", CHANGES(MOVE("a", "a/b"))) == ERROR_BAD_REQUEST);
    CHECK(error_of("a = 1", "", CHANGES(MOVE("a", ""))) == ERROR_BAD_REQUEST);
    CHECK(error_of("a = 1", "", CHANGES(MOVE("", "a"))) == ERROR_BAD_REQUEST);
    CHECK(error_of("a = 1", "", CHANGES(MOVE("a", "~"))) == ERROR_BAD_REQUEST);
}

static void test_comments(void)
{
    CHECK(becomes("a = 1", "", CHANGES(COMMENT("a", "x")), "# x\na = 1", "# x\na = 1"));
    CHECK(becomes("# y\na = 1", "a = 2", CHANGES(COMMENT("a", "x")), "# x\na = 2", "# x\na = 2"));
    CHECK(becomes("# y\na = 1", "# x\na = 2", CHANGES(COMMENT("a", NULL)), "a = 2", "# y\na = 2"));
    CHECK(becomes("[a]\nb = 1", "", CHANGES(COMMENT("a", "x")), "# x\n[a]", "# x\n[a]\nb = 1"));
    CHECK(becomes("a = 1\n# y", "", CHANGES(COMMENT("", "x")), "# x", "a = 1\n# x"));
    CHECK(becomes("a = [1, 2]", "", CHANGES(COMMENT("a", "x")), "# x\na = [1, 2]", "# x\na = [1, 2]"));
    CHECK(does_nothing("# y\na = 1", "", CHANGES(COMMENT("a", NULL))));
    CHECK(becomes("[[a]]\n# y\nb = 1", "", CHANGES(COMMENT("a/0/b", NULL)), "[[a]]\nb = 1", "[[a]]\nb = 1"));
    CHECK(error_of("a = 1", "", CHANGES(COMMENT("b", "x"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = 1", "", CHANGES(COMMENT("a", "\x01"))) == ERROR_BAD_REQUEST);
}

/* Each change sees those before it, and the last one refused refuses all. */
static void test_several(void)
{
    CHECK(becomes("[a]\nb = 1", "", CHANGES(SET_EMPTY("n", DB_OBJECT), SET("n/x", 1), MOVE("n/x", "a/x"),
                                          REMOVE("n"), SET("a/b", 3), REMOVE("a/b")),
                  "[a]\nx = 1", "[a]\nb = 1\nx = 1"));
    CHECK(becomes("a = [1]", "", CHANGES(SET("a/-", 2), SET("a/-", 3), REMOVE("a/0")), "a = [2, 3]", "a = [2, 3]"));
    CHECK(becomes("a = [1]", "", CHANGES(SET("a/-", 2), REMOVE("a")), "", "a = [1]"));
    CHECK(error_of("a = [1]", "b = 1", CHANGES(SET("b", 2), SET("a/-", 2), REMOVE("c"))) == ERROR_NOT_FOUND);
    CHECK(error_of("a = 1", "b = 1", CHANGES(REMOVE("b"), REMOVE("b"))) == ERROR_NOT_FOUND);
}

/* ---- Without defaults it is an ordinary database ---- */

static unsigned random_number(unsigned below)
{
    static unsigned state = 1;

    state = state * 1103515245 + 12345;
    return (state >> 12) % below;
}

static const char *random_key(char key[40])
{
    static const char *const names[] = { "a", "b", "c", "0", "1", "-" };
    unsigned levels = 1 + random_number(3);

    key[0] = '\0';
    for (unsigned i = 0; i < levels; i++) {
        strcat(key, i ? "/" : "");
        strcat(key, names[random_number(6)]);
    }
    return key;
}

static void test_without_defaults(void)
{
    Node *nothing = node_create(NULL, DB_OBJECT);
    MemoryDatabase *plain = db_memory_create(NULL), *user = db_memory_create(NULL);
    unsigned done = 0;

    for (unsigned i = 0; i < 4000; i++) {
        static const DbType types[] = { DB_INT, DB_OBJECT, DB_LIST, DB_OBJECT };
        char key[40], new_key[40], expected[64];
        ChangeList list = { 0 };
        DbChange changes[2] = { { .action = 1 + random_number(4), .key = random_key(key) } };

        if (changes[0].action == DB_REMOVE && random_number(3))
            changes[0].action = DB_SET;
        if (changes[0].action == DB_SET)
            changes[0].value = (DbValue){ .type = types[random_number(4)], .integer = i };
        if (changes[0].action == DB_COMMENT)
            changes[0].value.text = random_number(2) ? "text" : NULL;
        changes[0].new_key = random_key(new_key);
        changes[0].replace = random_number(2);
        snprintf(expected, sizeof expected, "%u: %d %s", i, (int)changes[0].action, key);

        Error e = db_memory_update(plain, changes);
        Error mine = layers_translate(nothing, db_memory_root(user), changes, &list);
        if (mine == OK && list.count > 0)
            CHECK(db_memory_update(user, list.items) == OK);
        changes_free(&list);
        if (e != mine)
            printf("%s %s: %s, not %s\n", expected, new_key, error_text(mine), error_text(e));
        CHECK(e == mine);
        done += e == OK;

        char *text, *right;
        size_t size, right_size;
        /* The order of the names may differ, so only the sizes. */
        CHECK(toml_write(db_memory_root(plain), &right, &right_size) == OK);
        CHECK(toml_write(db_memory_root(user), &text, &size) == OK && size == right_size);
        mem_free(text);
        mem_free(right);
    }
    CHECK(done > 500);
    db_memory_free(plain);
    db_memory_free(user);
    node_free(nothing);
}

void kernel_main(void)
{
    test_combining();
    test_setting();
    test_removing();
    test_moving();
    test_comments();
    test_several();
    test_without_defaults();
    test_end();
}
