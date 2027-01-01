/* What was given, from the kernel's side: a GivenThing that only counts, in /shared and in a folder that ends. With
 * programs: process-given.c. */
#include "ipc-things.h"
#include "platform_limits.h"

#define STACK 8192
#define ROUNDS 1000

/* ---- A thing that counts ---- */

typedef struct {
    GivenThing thing; /* first */
    atomic_int saved, thrown, taken;
} Counted;

static void end_counted(GivenThing *thing, bool save)
{
    Counted *c = (Counted *)thing;

    /* Without the lock of ipc, or this would never return. */
    CHECK(look("/shared/nothing") == ERROR_FILE_NOT_FOUND);
    atomic_fetch_add(save ? &c->saved : &c->thrown, 1);
}

static Counted new_counted(ResourceType opens_as)
{
    return (Counted){ .thing = { .opens_as = opens_as, .end = end_counted } };
}

static bool counts_are(const Counted *c, int saved, int thrown, int taken)
{
    return atomic_load(&c->saved) == saved && atomic_load(&c->thrown) == thrown && atomic_load(&c->taken) == taken;
}

static Error give(const char *folder, const char *name, Counted *c)
{
    OpenResource *open;
    Resource *resource;
    Error e = resolver_open(folder, OPEN_WRITE, &open);

    CHECK(e == OK);
    if (e != OK)
        return e;
    CHECK(resolver_begin(open, &resource) == OK);
    e = created_folder_give(resource, name, &c->thing);
    resolver_end(open);
    resolver_close(open);
    return e;
}

static Error take_it(GivenThing *thing, void *arg)
{
    *(Counted **)arg = (Counted *)thing;
    return OK;
}

static Error refuse(GivenThing *thing, void *arg)
{
    (void)thing, (void)arg;
    return ERROR_NOT_SUPPORTED;
}

static Error take(const char *path, Error (*accept)(GivenThing *thing, void *arg))
{
    OpenResource *open;
    Resource *resource;
    Counted *c = NULL;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e != OK)
        return e;
    CHECK(resolver_begin(open, &resource) == OK && resource->type == RESOURCE_GIVEN);
    e = created_given_take(resource, accept, &c);
    resolver_end(open);
    resolver_close(open);
    if (c)
        atomic_fetch_add(&c->taken, 1);
    return e;
}

/* ---- /dev/test: a folder whose owner ends ---- */

static CreatedFolder *owned;

static Error open_owned(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    return owned ? created_folder_open(owned, inside, how, resource) : ERROR_FILE_NOT_FOUND;
}

static void begin_owner(void)
{
    owned = created_folder_new();
    CHECK(owned);
}

static void end_owner(void)
{
    CreatedFolder *old = owned;

    owned = NULL;
    created_folder_end(old);
}

/* ---- The tests ---- */

static void test_give_errors(Database *shared)
{
    char too_long[300];
    Counted c = new_counted(RESOURCE_STREAM);

    memset(too_long, 'x', sizeof too_long - 1);
    too_long[sizeof too_long - 1] = '\0';
    CHECK(create(shared, "s", "type=stream") == OK && create(shared, "p", "type=pty columns=80 rows=24") == OK);
    CHECK(create(shared, "d", "type=database") == OK && create(shared, "f", "type=folder") == OK);
    CHECK(give("/shared", "s", &c) == ERROR_FILE_EXISTS);
    CHECK(give("/shared", "..", &c) == ERROR_FILE_BAD_NAME && give("/shared", "", &c) == ERROR_FILE_BAD_NAME &&
          give("/shared", "a/b", &c) == ERROR_FILE_BAD_NAME && give("/shared", too_long, &c) == ERROR_FILE_BAD_NAME);
    CHECK(give("/shared/p", "x", &c) == ERROR_NOT_SUPPORTED);
    CHECK(give("/shared/d", "x", &c) == ERROR_NOT_SUPPORTED);
    CHECK(give("/tmp", "x", &c) == ERROR_NOT_SUPPORTED && give("/", "x", &c) == ERROR_NOT_SUPPORTED);

    OpenResource *open;
    Resource *folder;
    CHECK(resolver_open("/shared/f", OPEN_WRITE, &open) == OK && resolver_begin(open, &folder) == OK);
    CHECK(remove_name(shared, "f") == OK);
    CHECK(created_folder_give(folder, "x", &c.thing) == ERROR_FILE_NOT_FOUND);
    resolver_end(open);
    resolver_close(open);

    begin_owner();
    CHECK(resolver_open("/dev/test", OPEN_WRITE, &open) == OK && resolver_begin(open, &folder) == OK);
    end_owner();
    CHECK(created_folder_give(folder, "x", &c.thing) == ERROR_GONE);
    resolver_end(open);
    resolver_close(open);

    CHECK(give("/shared", "x", &c) == OK && give("/shared", "x", &c) == ERROR_FILE_EXISTS);
    CHECK(take("/shared/x", take_it) == OK && counts_are(&c, 0, 0, 1));
    for (const char *name = "spd"; *name; name++)
        CHECK(remove_name(shared, (char[]){ *name, '\0' }) == OK);
    CHECK(read_value("things") == 0);
}

/* Takes until little more than MEMORY_KEPT_FREE is left. */
static void test_no_memory(void)
{
    enum { MOST = 64 };
    void *taken[MOST];
    Counted c = new_counted(RESOURCE_STREAM);
    size_t each = (mem_free_size() - MEMORY_KEPT_FREE) / MOST;
    int count = 0;

    while (count < MOST && (taken[count] = mem_alloc(each)))
        count++;
    CHECK(count == MOST);
    CHECK(give("/shared", "x", &c) == ERROR_NO_MEMORY);
    while (count > 0)
        mem_free(taken[--count]);
    CHECK(read_value("things") == 0 && counts_are(&c, 0, 0, 0));
    CHECK(look("/shared/x") == ERROR_FILE_NOT_FOUND);
}

static void test_listing(Database *shared)
{
    static const struct {
        ResourceType type;
        const char *name;
    } types[] = { { RESOURCE_STREAM, "stream" }, { RESOURCE_BLOCK, "block" }, { RESOURCE_DATABASE, "database" } };

    for (size_t i = 0; i < 3; i++) {
        Counted c = new_counted(types[i].type);

        CHECK(give("/shared", "x", &c) == OK);
        CHECK(lists(keys_of(shared, ""), "x ") && lists(keys_of(shared, "x"), "type date open_as "));
        CHECK(text_is(shared, "x/type", "given") && text_is(shared, "x/open_as", types[i].name));
        CHECK(type_error(shared, "x/date") == OK);
        CHECK(type_error(shared, "x/size") == ERROR_NOT_FOUND && type_error(shared, "x/id") == ERROR_NOT_FOUND &&
              type_error(shared, "x/read_only") == ERROR_NOT_FOUND);
        CHECK(counts_are(&c, 0, 0, 0) && take("/shared/x", take_it) == OK);
    }
    CHECK(create(shared, "x", "type=given") == ERROR_NOT_SUPPORTED);
    CHECK(create(shared, "s", "type=stream") == OK && type_error(shared, "s/open_as") == ERROR_NOT_FOUND);
    CHECK(remove_name(shared, "s") == OK);
}

static void test_never_taken(Database *shared)
{
    Counted removed = new_counted(RESOURCE_STREAM), replaced = new_counted(RESOURCE_STREAM),
            first = new_counted(RESOURCE_BLOCK), second = new_counted(RESOURCE_DATABASE);

    CHECK(give("/shared", "x", &removed) == OK && remove_name(shared, "x") == OK);
    CHECK(counts_are(&removed, 0, 1, 0) && take("/shared/x", take_it) == ERROR_FILE_NOT_FOUND);

    CHECK(give("/shared", "x", &replaced) == OK && give("/shared", "y", &first) == OK);
    CHECK(move_name(shared, "y", shared, "x", false) == ERROR_FILE_EXISTS);
    CHECK(move_name(shared, "y", shared, "x", true) == OK && counts_are(&replaced, 0, 1, 0));
    CHECK(take("/shared/x", take_it) == OK && counts_are(&first, 0, 0, 1));

    begin_owner();
    Database *own = open_db("/dev/test");
    CHECK(create(own, "f", "type=folder") == OK);
    first = new_counted(RESOURCE_BLOCK);
    CHECK(give("/dev/test", "x", &first) == OK && give("/dev/test/f", "y", &second) == OK);
    end_owner();
    CHECK(counts_are(&first, 1, 0, 0) && counts_are(&second, 1, 0, 0));
    CHECK(db_close(own) == OK && read_value("things") == 0);

    /* Somebody has it open, without having taken it, when its owner ends. */
    OpenResource *open;
    Resource *resource;
    begin_owner();
    first = new_counted(RESOURCE_BLOCK);
    CHECK(give("/dev/test", "x", &first) == OK && resolver_open("/dev/test/x", OPEN_READ, &open) == OK);
    CHECK(resolver_begin(open, &resource) == OK);
    end_owner();
    CHECK(created_given_take(resource, take_it, &(Counted *){ NULL }) == ERROR_FILE_NOT_FOUND);
    CHECK(counts_are(&first, 1, 0, 0));
    resolver_end(open);
    resolver_close(open);
}

static void test_names(Database *shared)
{
    Counted c = new_counted(RESOURCE_STREAM);

    CHECK(create(shared, "f", "type=folder") == OK && create(shared, "l", "type=link to=/shared/f/z") == OK);
    Database *folder = open_db("/shared/f");
    CHECK(give("/shared", "x", &c) == OK && move_name(shared, "x", shared, "y", false) == OK);
    CHECK(look("/shared/x") == ERROR_FILE_NOT_FOUND && look("/shared/y") == OK);
    CHECK(move_name(shared, "y", folder, "z", false) == OK && look("/shared/y") == ERROR_FILE_NOT_FOUND);
    CHECK(look("/shared/f/z/a") == ERROR_FILE_NOT_FOLDER);
    CHECK(take("/shared/l", refuse) == ERROR_NOT_SUPPORTED && look("/shared/f/z") == OK);
    CHECK(take("/shared/l", take_it) == OK && counts_are(&c, 0, 0, 1));
    CHECK(look("/shared/l") == ERROR_FILE_NOT_FOUND && look("/shared/f/z") == ERROR_FILE_NOT_FOUND);
    CHECK(db_close(folder) == OK && remove_name(shared, "f") == OK && remove_name(shared, "l") == OK);
}

/* Nothing in the kernel opens it, nor takes it. */
static void test_kernel_opens(void)
{
    Counted c = new_counted(RESOURCE_STREAM);
    ValueData path = { .text = "/shared/x" };
    Stream *stream;
    Block *block;
    Database *db;
    char answer[100];

    CHECK(give("/shared", "x", &c) == OK);
    CHECK(stream_open("/shared/x", OPEN_READ, &stream, 0) == ERROR_WRONG_TYPE && !stream);
    CHECK(block_open("/shared/x", OPEN_WRITE, &block) == ERROR_WRONG_TYPE && !block);
    CHECK(db_open("/shared/x", OPEN_READ, &db, NULL, 0) == ERROR_WRONG_TYPE && !db);
    CHECK(stream_open("/shared/x", OPEN_WRITE | OPEN_NEW, &stream, 0) == ERROR_FILE_EXISTS);
    const Action *actions = part_find("resolver")->actions;
    for (const Action *a = actions; a->name; a++) {
        if (strcmp(a->name, "read") == 0)
            CHECK(a->run(part_find("resolver"), &path, answer, sizeof answer) == ERROR_WRONG_TYPE);
        if (strcmp(a->name, "find") == 0)
            CHECK(a->run(part_find("resolver"), &path, answer, sizeof answer) == OK &&
                  strcmp(answer, "/shared/x: given") == 0);
    }
    CHECK(take("/shared/x", take_it) == OK && counts_are(&c, 0, 0, 1));
}

static void test_subscription(Database *shared)
{
    Counted c = new_counted(RESOURCE_STREAM);
    Stream *all, *one, *other;

    CHECK(db_subscribe(shared, "", &all) == OK && db_subscribe(shared, "a~0b", &one) == OK &&
          db_subscribe(shared, "other", &other) == OK);
    CHECK(give("/shared", "a~b", &c) == OK && reads(all, "") && reads(one, ""));
    CHECK(take("/shared/a~b", refuse) == ERROR_NOT_SUPPORTED && read_error(all) == ERROR_TIME_LIMIT);
    CHECK(take("/shared/a~b", take_it) == OK && reads(all, "") && reads(one, ""));
    CHECK(read_error(other) == ERROR_TIME_LIMIT);
    CHECK(stream_close(all) == OK && stream_close(one) == OK && stream_close(other) == OK);
}

/* ---- Two threads ---- */

static atomic_int round_now, rounds_done, got;

static void take_each(void *arg)
{
    (void)arg;
    for (int i = 1; i <= ROUNDS; i++) {
        while (atomic_load(&round_now) < i)
            thread_sleep(0);
        Error e = take("/shared/x", take_it);
        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
        atomic_fetch_add(&got, e == OK);
        atomic_fetch_add(&rounds_done, 1);
    }
}

static void test_race(void)
{
    Counted c = new_counted(RESOURCE_STREAM);

    for (int i = 0; i < 2; i++)
        CHECK(thread_create("take", take_each, NULL, STACK, PRIORITY_NORMAL));
    for (int i = 1; i <= ROUNDS; i++) {
        CHECK(give("/shared", "x", &c) == OK);
        atomic_store(&round_now, i);
        WAIT_SOON(atomic_load(&rounds_done) == 2 * i);
        CHECK(atomic_load(&got) == i);
        if (atomic_load(&got) != i)
            test_end();
    }
    CHECK(counts_are(&c, 0, 0, ROUNDS) && read_value("things") == 0);
}

void kernel_main(void)
{
    resolver_init();
    ramdisk_init();
    ipc_init();
    Place *place = resolver_add("test", open_owned, NULL);
    CHECK(place);
    Database *shared = open_db("/shared");
    size_t before = mem_free_size();
    test_give_errors(shared);
    test_no_memory();
    test_listing(shared);
    test_never_taken(shared);
    test_names(shared);
    test_kernel_opens();
    test_subscription(shared);
    CHECK(mem_free_size() >= before);
    test_race();
    CHECK(read_value("folders") == 1 && db_close(shared) == OK);
    resolver_remove(place);
    test_end();
}
