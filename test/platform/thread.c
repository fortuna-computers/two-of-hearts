#include "kernel.h"
#include "test.h"

#define THREADS 20
#define ROUNDS 10000

static Thread *main_thread;
static atomic_int done, wakes_sent;

/* The last thing a helper thread does. The main thread never ends, so waking it is safe. */
static void finish(void)
{
    atomic_fetch_add(&done, 1);
    thread_wake(main_thread);
    atomic_fetch_add(&wakes_sent, 1);
}

static void wait_for(int count)
{
    while (atomic_load(&done) < count)
        thread_sleep(FOREVER);
    while (atomic_load(&wakes_sent) < count) /* or one could come during the next test */
        thread_sleep(1);
    atomic_store(&done, 0);
    atomic_store(&wakes_sent, 0);
    thread_sleep(0); /* drops a wake left over */
}

static Thread *start(void (*run)(void *), void *arg)
{
    Thread *t = thread_create("test", run, arg, 4096, PRIORITY_NORMAL);

    CHECK(t != NULL);
    if (!t)
        test_end();
    return t;
}

static int arguments[THREADS];
static Thread *selves[THREADS];

static void note_self(void *arg)
{
    int *argument = arg;

    selves[*argument] = thread_self();
    finish();
    thread_sleep(FOREVER); /* stays, so that no two share an address */
}

static void test_create(void)
{
    Thread *created[THREADS];

    for (int i = 0; i < THREADS; i++) {
        arguments[i] = i;
        created[i] = start(note_self, &arguments[i]);
    }
    wait_for(THREADS);
    for (int i = 0; i < THREADS; i++) {
        CHECK(selves[i] == created[i]);
        for (int j = 0; j < i; j++)
            CHECK(selves[i] != selves[j]);
    }
    for (int i = 0; i < THREADS; i++)
        thread_wake(created[i]);
}

static void test_wake_before_sleep(void)
{
    Thread *self = thread_self();

    CHECK(!thread_sleep(0));
    thread_wake(self);
    CHECK(thread_sleep(0));
    CHECK(!thread_sleep(0));

    thread_wake(self);
    CHECK(thread_sleep(1000));

    thread_wake(self);
    CHECK(thread_sleep(FOREVER));

    thread_wake(self);
    thread_wake(self);
    thread_wake(self);
    CHECK(thread_sleep(0));
    CHECK(!thread_sleep(0));
}

static void test_time_runs_out(void)
{
    uint64_t start_us = time_now_us();
    bool woken = thread_sleep(50);
    uint64_t took = time_now_us() - start_us;

    CHECK(!woken);
    CHECK(took >= 50000);
    CHECK(took < SOON_US);
}

static void wake_main_later(void *arg)
{
    (void)arg;
    thread_sleep(20);
    thread_wake(main_thread);
}

static void test_woken_while_asleep(void)
{
    start(wake_main_later, NULL);
    CHECK(thread_sleep(10000));
    start(wake_main_later, NULL);
    CHECK(thread_sleep(FOREVER));
}

static atomic_int turn;

static void answer(void *arg)
{
    (void)arg;
    for (int i = 0; i < ROUNDS; i++) {
        while (atomic_load(&turn) != 1)
            thread_sleep(FOREVER);
        atomic_store(&turn, 0);
        thread_wake(main_thread);
    }
    /* Never ends: the main thread's last wake may still be on its way. */
    for (;;)
        thread_sleep(FOREVER);
}

static void test_wake_each_other(void)
{
    Thread *other = start(answer, NULL);

    for (int i = 0; i < ROUNDS; i++) {
        atomic_store(&turn, 1);
        thread_wake(other);
        while (atomic_load(&turn) != 0)
            thread_sleep(FOREVER);
    }
}

static void only_finish(void *arg)
{
    (void)arg;
    finish();
}

static void test_many_one_after_the_other(void)
{
    for (int i = 0; i < 1000; i++) {
        start(only_finish, NULL);
        wait_for(1);
    }
}

void kernel_main(void)
{
    main_thread = thread_self();
    CHECK(main_thread != NULL);
    test_create();
    test_wake_before_sleep();
    test_time_runs_out();
    test_woken_while_asleep();
    test_wake_each_other();
    test_many_one_after_the_other();
    test_end();
}
