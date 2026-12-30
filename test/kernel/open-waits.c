/* Opens that take long: `opened`, with a module of the test's own. */
#include "database.h"
#include "resolver.h"
#include "resolver/waits.h"
#include "stream.h"
#include "test.h"

/* ---- /dev/test: a stream and a database that open when the test says so ---- */

#define ROUNDS 10000
#define MANY 4 /* threads that open at once */

typedef struct {
    Resource resource; /* first */
    _Atomic(Error) answer;
    atomic_int asked, closes, uses; /* uses: calls of anything else, which must wait for the OK */
} Slow;

static Error slow_opened(Resource *resource)
{
    Slow *s = (Slow *)resource;

    atomic_fetch_add(&s->asked, 1);
    return atomic_load(&s->answer);
}

static void slow_close(Resource *resource)
{
    atomic_fetch_add(&((Slow *)resource)->closes, 1);
}

static void use(Resource *resource)
{
    Slow *s = (Slow *)resource;

    CHECK(atomic_load(&s->answer) == OK);
    atomic_fetch_add(&s->uses, 1);
}

static Error read_slow(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                       char *sender)
{
    (void)position;
    (void)sender;
    use(resource);
    if (to && size > 0) {
        *(char *)to = 'x';
        *got = 1;
    }
    return OK;
}

static Error list_slow(Resource *resource, const char *inside, Names *names)
{
    use(resource);
    return inside[0] ? ERROR_NOT_FOUND : names_add(names, "a", NULL);
}

static Error get_slow(Resource *resource, const char *key, DbValue *value)
{
    use(resource);
    if (strcmp(key, "a") != 0)
        return ERROR_NOT_FOUND;
    value->type = DB_INT;
    value->integer = 7;
    return OK;
}

static Slow stream = { .resource = { .type = RESOURCE_STREAM, .opened = slow_opened,
                                     .read = read_slow, .close = slow_close } };
static Slow database = { .resource = { .type = RESOURCE_DATABASE, .opened = slow_opened,
                                       .list = list_slow, .get = get_slow, .close = slow_close } };
static Slow plain = { .resource = { .type = RESOURCE_STREAM, .read = read_slow,
                                    .close = slow_close } };
static Slow block = { .resource = { .type = RESOURCE_BLOCK, .opened = slow_opened,
                                    .close = slow_close } };

/* It is ready by the time that the first question is answered, but only after it. */
static Error opened_at_once(Resource *resource);
static Slow restless = { .resource = { .type = RESOURCE_STREAM, .opened = opened_at_once,
                                       .read = read_slow, .close = slow_close } };

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static const struct {
        const char *name;
        Slow *slow;
    } things[] = { { "stream", &stream }, { "database", &database }, { "plain", &plain },
                   { "block", &block }, { "restless", &restless } };

    (void)instance;
    (void)how;
    for (size_t i = 0; i < sizeof things / sizeof things[0]; i++)
        if (strcmp(things[i].name, inside) == 0) {
            *resource = &things[i].slow->resource;
            return OK;
        }
    return ERROR_FILE_NOT_FOUND;
}

static void reset(Slow *s, Error answer)
{
    atomic_store(&s->answer, answer);
    atomic_store(&s->asked, 0);
    atomic_store(&s->closes, 0);
    atomic_store(&s->uses, 0);
}

static void change(Slow *s, Error answer)
{
    atomic_store(&s->answer, answer);
    resolver_ready(&s->resource);
}

/* ---- Opening in another thread ---- */

/* The resolver asks before each sleep, so it also tells that a thread is about to wait. */
static atomic_int sleeps;
static _Atomic(Thread *) stopped_thread;

static bool is_stopped(void)
{
    atomic_fetch_add(&sleeps, 1);
    return thread_self() == atomic_load(&stopped_thread);
}

typedef enum { AS_STREAM, AS_DATABASE, AS_TEXT } As; /* AS_TEXT: a stream of a database */

typedef struct {
    As as;
    uint32_t limit_ms;
    Thread *thread;
    Error error;
    uint64_t took_us;
    bool right; /* what it gave could be used, or it gave nothing after an error */
    atomic_bool over;
} Open;

static bool use_stream(Stream *s, const char *starts)
{
    char got[16];
    size_t size;
    /* With a limit: several threads read the same at once, and with 0 all but one get nothing. */
    bool right = stream_read(s, got, sizeof got, &size, 10000) == OK && size >= strlen(starts) &&
                 memcmp(got, starts, strlen(starts)) == 0;

    return stream_close(s) == OK && right;
}

static bool use_database(Database *db)
{
    int64_t value = 0;
    bool right = db_get_int(db, "a", &value) == OK && value == 7;

    return db_close(db) == OK && right;
}

static void open_it(Open *o)
{
    Stream *s = NULL;
    Database *db = NULL;
    uint64_t start = time_now_us();

    if (o->as == AS_DATABASE)
        o->error = db_open("/dev/test/database", OPEN_READ, &db, NULL, o->limit_ms);
    else
        o->error = stream_open(o->as == AS_TEXT ? "/dev/test/database" : "/dev/test/stream",
                               OPEN_READ, &s, o->limit_ms);
    o->took_us = time_now_us() - start;
    if (o->error != OK)
        o->right = !s && !db;
    else
        o->right = db ? use_database(db) : use_stream(s, o->as == AS_TEXT ? "a = 7" : "x");
}

static void run_open(void *arg)
{
    Open *o = arg;

    open_it(o);
    atomic_store(&o->over, true);
}

static void start_open(Open *o)
{
    atomic_store(&o->over, false);
    o->thread = thread_create("open", run_open, o, 8192, PRIORITY_NORMAL);
    CHECK(o->thread);
}

/* Returns when it is about to sleep. */
static void start_waiting(Open *o)
{
    int before = atomic_load(&sleeps);

    start_open(o);
    WAIT_SOON(atomic_load(&sleeps) > before);
    CHECK(atomic_load(&sleeps) > before && !atomic_load(&o->over));
}

static Error finish(Open *o)
{
    WAIT_SOON(atomic_load(&o->over));
    CHECK(atomic_load(&o->over));
    if (!atomic_load(&o->over))
        test_end();
    CHECK(o->right);
    return o->error;
}

/* ---- The tests ---- */

static Slow *slow_of(As as)
{
    return as == AS_STREAM ? &stream : &database;
}

static void test_one(As as)
{
    Slow *s = slow_of(as);
    Open o = { .as = as };

    reset(s, OK);
    open_it(&o);
    CHECK(o.error == OK && o.right && atomic_load(&s->asked) == 1 && atomic_load(&s->closes) == 1);

    reset(s, ERROR_NOTHING_NOW);
    o.limit_ms = 0;
    open_it(&o);
    CHECK(o.error == ERROR_TIME_LIMIT && o.right && atomic_load(&s->asked) == 1);
    CHECK(atomic_load(&s->uses) == 0 && atomic_load(&s->closes) == 1);

    /* Never. */
    reset(s, ERROR_NOTHING_NOW);
    o.limit_ms = 50;
    start_open(&o);
    CHECK(finish(&o) == ERROR_TIME_LIMIT && o.took_us >= 50000);
    CHECK(atomic_load(&s->uses) == 0 && atomic_load(&s->closes) == 1);

    /* Later. */
    reset(s, ERROR_NOTHING_NOW);
    o.limit_ms = FOREVER;
    start_waiting(&o);
    thread_sleep(50);
    CHECK(!atomic_load(&o.over) && atomic_load(&s->uses) == 0 && atomic_load(&s->closes) == 0);
    change(s, OK);
    CHECK(finish(&o) == OK && atomic_load(&s->uses) > 0 && atomic_load(&s->closes) == 1);

    /* It fails, at once and later. */
    reset(s, ERROR_NOT_SUPPORTED);
    open_it(&o);
    CHECK(o.error == ERROR_NOT_SUPPORTED && o.right);
    CHECK(atomic_load(&s->uses) == 0 && atomic_load(&s->closes) == 1);
    reset(s, ERROR_NOTHING_NOW);
    start_waiting(&o);
    change(s, ERROR_NOT_SUPPORTED);
    CHECK(finish(&o) == ERROR_NOT_SUPPORTED);
    CHECK(atomic_load(&s->uses) == 0 && atomic_load(&s->closes) == 1);

    /* The program is being stopped. */
    reset(s, ERROR_NOTHING_NOW);
    start_waiting(&o);
    atomic_store(&stopped_thread, o.thread);
    thread_wake(o.thread);
    CHECK(finish(&o) == ERROR_STOPPED && atomic_load(&s->closes) == 1);
    atomic_store(&stopped_thread, NULL);
}

static void test_not_asked(void)
{
    Stream *s;
    Database *db;

    reset(&plain, OK);
    CHECK(stream_open("/dev/test/plain", OPEN_READ, &s, 0) == OK && use_stream(s, "x"));
    CHECK(atomic_load(&plain.asked) == 0 && atomic_load(&plain.closes) == 1);

    /* The wrong type is known without waiting. */
    reset(&block, ERROR_NOTHING_NOW);
    reset(&stream, ERROR_NOTHING_NOW);
    CHECK(stream_open("/dev/test/block", OPEN_READ, &s, FOREVER) == ERROR_WRONG_TYPE && !s);
    CHECK(db_open("/dev/test/stream", OPEN_READ, &db, NULL, FOREVER) == ERROR_WRONG_TYPE && !db);
    CHECK(atomic_load(&block.asked) == 0 && atomic_load(&stream.asked) == 0);
    CHECK(atomic_load(&block.closes) == 1 && atomic_load(&stream.closes) == 1);
}

static void test_several(void)
{
    Open opens[MANY], short_one = { .as = AS_STREAM, .limit_ms = 50 };

    reset(&stream, ERROR_NOTHING_NOW);
    for (int i = 0; i < MANY; i++) {
        opens[i] = (Open){ .as = AS_STREAM, .limit_ms = FOREVER };
        start_waiting(&opens[i]);
    }
    start_open(&short_one);
    CHECK(finish(&short_one) == ERROR_TIME_LIMIT);
    CHECK(atomic_load(&stream.closes) == 0); /* the others go on */
    for (int i = 0; i < MANY; i++)
        CHECK(!atomic_load(&opens[i].over));
    change(&stream, OK);
    for (int i = 0; i < MANY; i++)
        CHECK(finish(&opens[i]) == OK);
    CHECK(atomic_load(&stream.closes) >= 1);
}

/* Wakes that bring nothing: it goes on waiting, and the limit is still the first one. */
static void test_vain_wakes(void)
{
    Open o = { .as = AS_STREAM, .limit_ms = 200 };
    uint64_t start = time_now_us();

    reset(&stream, ERROR_NOTHING_NOW);
    start_open(&o);
    while (!atomic_load(&o.over) && time_now_us() - start < SOON_US) {
        resolver_ready(&stream.resource);
        thread_sleep(5);
    }
    CHECK(finish(&o) == ERROR_TIME_LIMIT && o.took_us >= 200000 && o.took_us < SOON_US / 2);
    CHECK(atomic_load(&stream.asked) > 2 && atomic_load(&stream.closes) == 1);
}

static Error opened_at_once(Resource *resource)
{
    Slow *s = (Slow *)resource;

    if (atomic_fetch_add(&s->asked, 1) % 2)
        return OK;
    resolver_ready(resource); /* before the thread can sleep */
    return ERROR_NOTHING_NOW;
}

static atomic_int round_wanted, round_over;
static Thread *round_thread; /* the one that opens */

/* Makes the stream ready at any moment of the open. */
static void make_ready(void *arg)
{
    (void)arg;
    for (int i = 1; i <= ROUNDS; i++) {
        while (atomic_load(&round_wanted) < i)
            thread_sleep(FOREVER);
        change(&stream, OK);
        atomic_store(&round_over, i);
        thread_wake(round_thread);
    }
}

static void test_no_wake_lost(void)
{
    Stream *s;
    int good = 0;

    reset(&restless, OK);
    for (int i = 0; i < ROUNDS; i++)
        if (stream_open("/dev/test/restless", OPEN_READ, &s, 10000) == OK) {
            good++;
            stream_close(s);
        }
    CHECK(good == ROUNDS && atomic_load(&restless.asked) == 2 * ROUNDS);

    round_thread = thread_self();
    Thread *other = thread_create("ready", make_ready, NULL, 8192, PRIORITY_NORMAL);
    CHECK(other);
    good = 0;
    for (int i = 1; i <= ROUNDS; i++) {
        atomic_store(&stream.answer, ERROR_NOTHING_NOW);
        atomic_store(&round_wanted, i);
        thread_wake(other);
        if (stream_open("/dev/test/stream", OPEN_READ, &s, 10000) == OK) {
            good++;
            stream_close(s);
        }
        while (atomic_load(&round_over) < i)
            thread_sleep(FOREVER);
    }
    CHECK(good == ROUNDS);
}

static void test_removed(Place *place)
{
    Open opens[] = { { .as = AS_STREAM, .limit_ms = FOREVER },
                     { .as = AS_DATABASE, .limit_ms = FOREVER },
                     { .as = AS_TEXT, .limit_ms = FOREVER } };

    reset(&stream, ERROR_NOTHING_NOW);
    reset(&database, ERROR_NOTHING_NOW);
    for (int i = 0; i < 3; i++)
        start_waiting(&opens[i]);
    resolver_remove(place);
    for (int i = 0; i < 3; i++)
        CHECK(finish(&opens[i]) == ERROR_GONE);
    CHECK(atomic_load(&stream.closes) == 1 && atomic_load(&database.closes) == 1);
    CHECK(atomic_load(&stream.uses) == 0 && atomic_load(&database.uses) == 0);
}

void kernel_main(void)
{
    resolver_init();
    Place *place = resolver_add("test", open_test, NULL);
    waits_set_stopped(is_stopped);
    test_one(AS_STREAM);
    test_one(AS_DATABASE);
    test_one(AS_TEXT);
    test_not_asked();
    test_several();
    test_vain_wakes();
    test_no_wake_lost();
    test_removed(place);
    waits_set_stopped(NULL);
    test_end();
}
