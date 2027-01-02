/* The locks of what is open: locks.c with threads of the kernel, and the calls res_lock and res_unlock with
 * use-locks.c of test/programs. */
#include "program-tests.h"

#include "block.h"
#include "process/locks.h"
#include "process/process_internal.h"

#define FILE_PATH "/tmp/file"
#define OTHER_PATH "/tmp/other"
#define LINK_PATH "/shared/link" /* to FILE_PATH */
#define BLOCK_PATH "/shared/block"

#define WAITING 5
#define THREADS 4
#define THINGS 3
#define ROUNDS 10000 /* of all the threads */
#ifdef __riscv
#define COUNTED 10000 /* by each of the two programs */
#else
#define COUNTED 50000
#endif

static const Process own = { .name = "own", .number = 77 };

static OpenResource *open_thing(const char *path)
{
    OpenResource *open;

    CHECK(resolver_open(path, OPEN_READ, &open) == OK);
    return open;
}

static Error try_lock(OpenResource *open, bool *died)
{
    return resource_lock(&own, open, "", 0, died);
}

/* ---- Threads of the kernel ---- */

typedef struct {
    OpenResource *open;
    uint32_t limit_ms;
    Error error;
    int place; /* the how manieth got it */
    bool keeps; /* until let_go */
    atomic_bool over;
} Waiting;

static atomic_int got_it;
static atomic_bool let_go;

static void wait_for_it(void *arg)
{
    Waiting *w = arg;
    bool died;

    w->error = resource_lock(&own, w->open, "", w->limit_ms, &died);
    if (w->error == OK) {
        w->place = atomic_fetch_add(&got_it, 1);
        while (w->keeps && !atomic_load(&let_go))
            thread_sleep(1);
        CHECK(!died && resource_unlock(w->open) == OK);
    }
    atomic_store(&w->over, true);
}

/* The one in the middle gives up. */
static void test_order(void)
{
    static Waiting waiting[WAITING];
    static const int places[WAITING] = { 0, 1, -1, 2, 3 };
    OpenResource *open = open_thing(FILE_PATH);
    bool died;

    CHECK(try_lock(open, &died) == OK && !died);
    CHECK(try_lock(open, &died) == ERROR_BAD_REQUEST);
    for (int i = 0; i < WAITING; i++) {
        waiting[i] = (Waiting){ .open = open, .limit_ms = i == 2 ? 100 : FOREVER, .place = -1 };
        CHECK(thread_create("waiting", wait_for_it, &waiting[i], 16 * KB, PRIORITY_NORMAL));
        thread_sleep(20); /* until it waits */
    }
    WAIT_SOON(atomic_load(&waiting[2].over));
    CHECK(waiting[2].error == ERROR_TIME_LIMIT && atomic_load(&got_it) == 0);
    CHECK(resource_unlock(open) == OK);
    for (int i = 0; i < WAITING; i++) {
        WAIT_SOON(atomic_load(&waiting[i].over));
        CHECK(atomic_load(&waiting[i].over) && waiting[i].place == places[i]);
    }
    CHECK(resource_unlock(open) == ERROR_BAD_REQUEST);

    /* Trying what another thread has. */
    CHECK(try_lock(open, &died) == OK);
    waiting[0] = (Waiting){ .open = open, .limit_ms = 0 };
    CHECK(thread_create("trying", wait_for_it, &waiting[0], 16 * KB, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&waiting[0].over));
    CHECK(waiting[0].error == ERROR_TIME_LIMIT && resource_unlock(open) == OK);
    resolver_close(open);
}

/* Who gives it back and wants it again at once comes after one that waited, also if that one hasn't run yet. */
static void test_again_at_once(void)
{
    static Waiting waiting;
    OpenResource *open = open_thing(FILE_PATH);
    bool died;

    for (int i = 0; i < 20; i++) {
        atomic_store(&let_go, false);
        waiting = (Waiting){ .open = open, .limit_ms = FOREVER, .keeps = true };
        CHECK(try_lock(open, &died) == OK);
        CHECK(thread_create("waiting", wait_for_it, &waiting, 16 * KB, PRIORITY_NORMAL));
        thread_sleep(20); /* until it waits */
        CHECK(resource_unlock(open) == OK && try_lock(open, &died) == ERROR_TIME_LIMIT);
        atomic_store(&let_go, true);
        WAIT_SOON(atomic_load(&waiting.over));
        CHECK(waiting.error == OK);
    }
    resolver_close(open);
}

/* More at once than locks.c has spares. */
static void test_many(void)
{
    static const char *const paths[] = { FILE_PATH, OTHER_PATH, BLOCK_PATH, "/tmp", "/shared", "/proc", "/" };
    enum { MANY = sizeof paths / sizeof paths[0] };
    OpenResource *open[MANY];
    bool died;

    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < MANY; i++) {
            open[i] = open_thing(paths[i]);
            CHECK(try_lock(open[i], &died) == OK && !died);
        }
        for (int i = 0; i < MANY; i++) {
            int which = round == 0 ? i : MANY - 1 - i;

            CHECK(try_lock(open[which], &died) == ERROR_BAD_REQUEST && resource_unlock(open[which]) == OK);
            CHECK(resource_unlock(open[which]) == ERROR_BAD_REQUEST);
            resolver_close(open[which]);
        }
    }
}

/* The same thing by two paths, and another one. */
static void test_which(void)
{
    OpenResource *file = open_thing(FILE_PATH), *link = open_thing(LINK_PATH), *other = open_thing(OTHER_PATH);
    bool died;

    CHECK(try_lock(file, &died) == OK && try_lock(link, &died) == ERROR_BAD_REQUEST);
    CHECK(try_lock(other, &died) == OK && resource_unlock(link) == OK);
    CHECK(resource_unlock(file) == ERROR_BAD_REQUEST && resource_unlock(other) == OK);

    /* The lock alone keeps it open, so nothing else gets its place. */
    CHECK(try_lock(file, &died) == OK);
    resolver_close(file);
    resolver_close(link);
    file = open_thing(FILE_PATH);
    CHECK(file == link && resource_unlock(file) == OK);

    /* Only those of the thread or process that ended. */
    static const Process another = { .name = "another", .number = 78 };
    CHECK(resource_lock(&another, other, "", 0, &died) == OK && try_lock(file, &died) == OK);
    process_locks_released(&another, NULL);
    CHECK(resource_unlock(other) == ERROR_BAD_REQUEST && try_lock(other, &died) == OK && died);
    CHECK(resource_unlock(other) == OK && try_lock(other, &died) == OK && !died);
    process_locks_released(&own, (const Thread *)&another);
    CHECK(resource_unlock(other) == OK);
    process_locks_released(&own, thread_self());
    CHECK(resource_unlock(file) == ERROR_BAD_REQUEST);

    /* Forgotten with the last that has it open. */
    resolver_close(file);
    file = open_thing(FILE_PATH);
    CHECK(try_lock(file, &died) == OK && !died && resource_unlock(file) == OK);
    resolver_close(file);
    resolver_close(other);
}

static OpenResource *things[THINGS];
static int inside[THINGS]; /* each with its lock, and nothing else */
static atomic_int running, taken, told, left;

static void use_locks(void *arg)
{
    unsigned random = (unsigned)(uintptr_t)arg;
    bool died;

    for (int i = 0; i < ROUNDS / THREADS; i++) {
        random = random * 1103515245 + 12345;
        int which = (int)((random >> 16) % THINGS);
        Error e = resource_lock(&own, things[which], "", (random >> 20) % 4 ? FOREVER : 0, &died);

        CHECK(e == OK || e == ERROR_TIME_LIMIT);
        if (e != OK)
            continue;
        atomic_fetch_add(&taken, 1);
        atomic_fetch_add(&told, died);
        CHECK(++inside[which] == 1);
        if ((random >> 24) % 16 == 0)
            thread_sleep(0);
        inside[which]--;
        if ((random >> 22) % 8 == 0) {
            atomic_fetch_add(&left, 1);
            process_locks_released(&own, thread_self());
        } else {
            CHECK(resource_unlock(things[which]) == OK);
        }
    }
    atomic_fetch_sub(&running, 1);
}

static void test_threads(void)
{
    static const char *const paths[THINGS] = { FILE_PATH, OTHER_PATH, BLOCK_PATH };
    bool died;

    for (int i = 0; i < THINGS; i++)
        things[i] = open_thing(paths[i]);
    atomic_store(&running, THREADS);
    for (uintptr_t i = 0; i < THREADS; i++)
        CHECK(thread_create("user", use_locks, (void *)(i + 1), 16 * KB, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0 && atomic_load(&taken) > ROUNDS / 2);
    for (int i = 0; i < THINGS; i++) {
        CHECK(try_lock(things[i], &died) == OK && resource_unlock(things[i]) == OK);
        atomic_fetch_add(&told, died);
        resolver_close(things[i]);
    }
    CHECK(atomic_load(&told) == atomic_load(&left)); /* each exactly once */
}

/* ---- Programs ---- */

static uint32_t count_with(const char *letter)
{
    char rounds[16];
    Started s[2];
    Block *block;
    uint32_t number = 0;

    snprintf(rounds, sizeof rounds, "%d", COUNTED);
    CHECK(block_open(BLOCK_PATH, OPEN_WRITE, &block) == OK);
    CHECK(block_write(block, 0, &number, sizeof number, NULL) == OK);
    for (int i = 0; i < 2; i++)
        start_program(&s[i], letter, BLOCK_PATH, rounds);
    for (int i = 0; i < 2; i++) {
        wait_end(&s[i]);
        check_worked(letter, &s[i].end);
    }
    wait_programs(0);
    CHECK(block_read(block, 0, &number, sizeof number, NULL) == OK && block_close(block) == OK);
    return number;
}

static void test_count(void)
{
    uint64_t start = time_now_us();

    CHECK(count_with("n") == 2 * COUNTED);
    log_info("test", "two programs took a lock %d times in %u ms", 2 * COUNTED,
             (unsigned)((time_now_us() - start) / 1000));
    log_info("test", "without it, %u of %d were lost", (unsigned)(2 * COUNTED - count_with("N")),
             2 * COUNTED);
}

/* path: where the next one looks. The test keeps it open, or it would be forgotten. */
static void check_told(const char *path)
{
    CHECK(run_program("t", path, "").result == 1);
    CHECK(run_program("t", path, "").result == 0);
}

static void test_holder_ends(void)
{
    OpenResource *open = open_thing(FILE_PATH);
    Started holder, next;
    bool died;

    CHECK(run_program("h", FILE_PATH, "f").reason == PROCESS_FINISHED);
    check_told(FILE_PATH);
    CHECK(run_program("h", FILE_PATH, "c").reason == PROCESS_CRASHED);
    check_told(LINK_PATH);

    /* Stopped, with another that waits. */
    start_waiting(&holder, "h", FILE_PATH, "s");
    start_waiting(&next, "w", LINK_PATH, "");
    CHECK(run_program("t", FILE_PATH, "").result == -ERROR_TIME_LIMIT);
    CHECK(run_program("t", OTHER_PATH, "").result == 0);
    CHECK(process_end(holder.number) == OK);
    wait_end(&holder);
    wait_end(&next);
    CHECK(holder.end.reason == PROCESS_STOPPED);
    CHECK(next.end.reason == PROCESS_FINISHED && next.end.result == 1);
    wait_programs(0);
    CHECK(run_program("t", FILE_PATH, "").result == 0);

    /* The one that waits is stopped, and leaves nothing. */
    CHECK(try_lock(open, &died) == OK && !died);
    start_waiting(&next, "w", FILE_PATH, "");
    CHECK(process_end(next.number) == OK);
    wait_end(&next);
    wait_programs(0);
    CHECK(next.end.reason == PROCESS_STOPPED && resource_unlock(open) == OK);
    CHECK(try_lock(open, &died) == OK && !died && resource_unlock(open) == OK);
    resolver_close(open);
}

void kernel_main(void)
{
    program_tests_init("use-locks");
    put_text(FILE_PATH, "hello");
    put_text(OTHER_PATH, "hello");
    create_shared("block", "block", "size", NULL, 4);
    create_shared("link", "link", "to", FILE_PATH, 0);

    check_works("a", FILE_PATH, "");
    size_t before = settled_memory();
    test_order();
    test_again_at_once();
    test_many();
    test_which();
    test_threads();
    test_holder_ends();
    check_works("a", FILE_PATH, "");
    check_memory(before);
    test_count();
    test_end();
}
