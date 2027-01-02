/* The threads of posix.1, compared with Linux (posix-compare.h). Without arguments: all that is compared. With a letter,
 * and a number for how many times: what only we have, or what takes many turns. test/kernel/posix-pthreads.c starts it.
 *
 * What several threads do at once has no line of its own: they check it with MUST, and a line follows after the join. */
#ifndef ON_LINUX
#include "posix-pthreads-linux.h"
#define ITSELF ""
#endif
#include "posix-compare.h"

#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <time.h>

/* These functions give their error, and don't set errno. */
#define TELL(call) SAY("%s: %s", #call, name_of_error(call))
#define TELL_OURS(ours, call) SAY_OURS(#call ": " ours, "%s: %s", #call, name_of_error(call))

static const char *name_of_error(int error)
{
    errno = error;
    return error ? error_name() : "0";
}

static void sleep_for(int ms)
{
    nanosleep(&(struct timespec){ ms / 1000, ms % 1000 * 1000000L }, NULL);
}

static int64_t now_us(void)
{
    struct timespec now;

    MUST(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return now.tv_sec * INT64_C(1000000) + now.tv_nsec / 1000;
}

static struct timespec after_us(clockid_t clock, int64_t us)
{
    struct timespec now;

    MUST(clock_gettime(clock, &now) == 0);
    us += now.tv_nsec / 1000;
    return (struct timespec){ now.tv_sec + (time_t)(us / 1000000), (long)(us % 1000000) * 1000 };
}

static struct timespec after(int ms)
{
    return after_us(CLOCK_REALTIME, ms * INT64_C(1000));
}

static void start(pthread_t *thread, void *(*run)(void *), void *data)
{
    MUST(pthread_create(thread, NULL, run, data) == 0);
}

static void join_all(const pthread_t *all, int count)
{
    for (int i = 0; i < count; i++)
        MUST(pthread_join(all[i], NULL) == 0);
}

static void *give_back(void *data)
{
    return data;
}

static int rounds; /* of what runs now */

/* ---- Mutexes ---- */

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER, recursive, checking;
static volatile int sum;

static void *add_many(void *data)
{
    (void)data;
    for (int i = 0; i < rounds; i++) {
        pthread_mutex_lock(&mutex);

        const int before = sum;

        if (i % 256 == 0) /* so that the others come to wait, also on the board, whose programs have one core */
            sleep_for(1);
        sum = before + 1;
        pthread_mutex_unlock(&mutex);
    }
    return NULL;
}

static void add_together(int times)
{
    pthread_t all[4];

    sum = 0;
    rounds = times;
    for (int i = 0; i < 4; i++)
        start(&all[i], add_many, NULL);
    join_all(all, 4);
    MUST(sum == 4 * times && pthread_mutex_trylock(&mutex) == 0 && pthread_mutex_unlock(&mutex) == 0);
}

static void *use_others_mutex(void *data)
{
    struct timespec soon = after(10);

    TELL(pthread_mutex_trylock(&recursive));
    TELL(pthread_mutex_unlock(&recursive));
    TELL(pthread_mutex_trylock(&checking));
    TELL(pthread_mutex_unlock(&checking));
    TELL(pthread_mutex_trylock(&mutex));
    TELL(pthread_mutex_timedlock(&mutex, &soon));
    TELL(pthread_mutex_timedlock(&checking, &soon)); /* over already */
    TELL(pthread_mutex_timedlock(&mutex, &(struct timespec){ 0, 1000000000 }));
    return data;
}

static void *take_all(void *data)
{
    struct timespec late = after(20000);

    MUST(pthread_mutex_timedlock(&mutex, &late) == 0 && pthread_mutex_lock(&recursive) == 0);
    MUST(pthread_mutex_lock(&checking) == 0 && pthread_mutex_unlock(&checking) == 0);
    MUST(pthread_mutex_unlock(&recursive) == 0 && pthread_mutex_unlock(&mutex) == 0);
    return data;
}

static void init_kind(pthread_mutex_t *which, int kind)
{
    pthread_mutexattr_t attributes;
    int now = -1;

    MUST(pthread_mutexattr_init(&attributes) == 0 && pthread_mutexattr_settype(&attributes, kind) == 0);
    MUST(pthread_mutexattr_gettype(&attributes, &now) == 0 && now == kind);
    MUST(pthread_mutex_init(which, &attributes) == 0 && pthread_mutexattr_destroy(&attributes) == 0);
}

static void kinds(void)
{
    struct timespec past = { 0, 0 };
    pthread_t thread;

    init_kind(&recursive, PTHREAD_MUTEX_RECURSIVE);
    init_kind(&checking, PTHREAD_MUTEX_ERRORCHECK);
    TELL(pthread_mutex_unlock(&checking));
    TELL(pthread_mutex_unlock(&recursive));
    TELL(pthread_mutex_timedlock(&mutex, &past)); /* free, so the limit doesn't count */
    TELL(pthread_mutex_trylock(&mutex));
    TELL(pthread_mutex_destroy(&mutex));
    TELL(pthread_mutex_lock(&recursive));
    TELL(pthread_mutex_lock(&recursive));
    TELL(pthread_mutex_trylock(&recursive));
    TELL(pthread_mutex_lock(&checking));
    TELL(pthread_mutex_lock(&checking));
    TELL(pthread_mutex_trylock(&checking));
    TELL(pthread_mutex_timedlock(&checking, &past));
    start(&thread, use_others_mutex, NULL);
    TELL(pthread_join(thread, NULL));

    start(&thread, take_all, NULL);
    sleep_for(10);
    TELL(pthread_mutex_unlock(&mutex));
    for (int i = 0; i < 3; i++) {
        sleep_for(2);
        TELL(pthread_mutex_unlock(&recursive));
    }
    TELL(pthread_mutex_unlock(&recursive));
    TELL(pthread_mutex_unlock(&checking));
    TELL(pthread_join(thread, NULL));
    TELL(pthread_mutex_destroy(&recursive));
    TELL(pthread_mutex_destroy(&checking));
}

static void mutex_attributes(void)
{
    pthread_mutexattr_t attributes;
    int value = -1;

    TELL(pthread_mutexattr_init(&attributes));
    TELL(pthread_mutexattr_gettype(&attributes, &value));
    SAY("kind %d", value);
    TELL(pthread_mutexattr_settype(&attributes, 77));
    TELL(pthread_mutexattr_getpshared(&attributes, &value));
    SAY("shared %d", value);
    TELL(pthread_mutexattr_setpshared(&attributes, PTHREAD_PROCESS_PRIVATE));
    TELL(pthread_mutexattr_setpshared(&attributes, 77));
    TELL(pthread_mutexattr_getrobust(&attributes, &value));
    SAY("robust %d", value);
    TELL(pthread_mutexattr_setrobust(&attributes, PTHREAD_MUTEX_STALLED));
    TELL(pthread_mutexattr_setrobust(&attributes, 77));
    TELL(pthread_mutexattr_getprotocol(&attributes, &value));
    SAY("protocol %d", value);
    TELL(pthread_mutexattr_setprotocol(&attributes, PTHREAD_PRIO_NONE));
    TELL(pthread_mutexattr_setprotocol(&attributes, 77));
    /* Nothing has needed these yet. */
    TELL_OURS("ENOTSUP", pthread_mutexattr_setpshared(&attributes, PTHREAD_PROCESS_SHARED));
    TELL_OURS("ENOTSUP", pthread_mutexattr_setrobust(&attributes, PTHREAD_MUTEX_ROBUST));
    TELL_OURS("ENOTSUP", pthread_mutexattr_setprotocol(&attributes, PTHREAD_PRIO_INHERIT));
    TELL(pthread_mutexattr_destroy(&attributes));
}

/* ---- Conditions ---- */

#define PLACES 4
#define THINGS_MOST 10000

static struct {
    pthread_mutex_t mutex;
    pthread_cond_t has_room, has_things;
    int things[PLACES];
    int count, first, given, taken;
} belt;

static uint8_t came[THINGS_MOST];

static void *fill_belt(void *data)
{
    for (bool more = true; more;) {
        pthread_mutex_lock(&belt.mutex);
        while (belt.count == PLACES && belt.given < rounds)
            pthread_cond_wait(&belt.has_room, &belt.mutex);
        more = belt.given < rounds;
        if (more) {
            belt.things[(belt.first + belt.count++) % PLACES] = belt.given++;
            pthread_cond_signal(&belt.has_things);
        } else {
            pthread_cond_broadcast(&belt.has_room);
        }
        pthread_mutex_unlock(&belt.mutex);
    }
    return data;
}

static void *empty_belt(void *data)
{
    for (bool more = true; more;) {
        pthread_mutex_lock(&belt.mutex);
        while (belt.count == 0 && belt.taken < rounds)
            pthread_cond_wait(&belt.has_things, &belt.mutex);
        more = belt.taken < rounds;
        if (more) {
            came[belt.things[belt.first]]++;
            belt.first = (belt.first + 1) % PLACES;
            belt.count--;
            belt.taken++;
            pthread_cond_signal(&belt.has_room);
        } else {
            pthread_cond_broadcast(&belt.has_things);
        }
        pthread_mutex_unlock(&belt.mutex);
    }
    return data;
}

static void queue_of_four(int things)
{
    pthread_t all[4];

    MUST(things <= THINGS_MOST);
    memset(&belt, 0, sizeof belt);
    memset(came, 0, sizeof came);
    rounds = things;
    for (int i = 0; i < 4; i++)
        start(&all[i], i % 2 ? fill_belt : empty_belt, NULL);
    join_all(all, 4);
    MUST(belt.count == 0);
    for (int i = 0; i < things; i++)
        MUST(came[i] == 1);
}

static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int waiting, woken;
static bool open_door;

static void *wait_at_door(void *data)
{
    pthread_mutex_lock(&mutex);
    waiting++;
    while (!open_door)
        pthread_cond_wait(&cond, &mutex);
    woken++;
    pthread_mutex_unlock(&mutex);
    return data;
}

static void close_door(void)
{
    open_door = false;
    waiting = woken = 0;
}

static void wait_until_waiting(int count)
{
    for (bool ready = false; !ready; sleep_for(1)) {
        pthread_mutex_lock(&mutex);
        ready = waiting == count;
        pthread_mutex_unlock(&mutex);
    }
}

static void let_all_in(void)
{
    pthread_mutex_lock(&mutex);
    open_door = true;
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&mutex);
}

static void conditions(void)
{
    struct timespec limit = after(10);
    pthread_condattr_t attributes;
    pthread_cond_t other;
    pthread_t all[6];
    clockid_t clock = 77;
    int shared = -1;

    TELL(pthread_cond_signal(&cond)); /* forgotten */
    TELL(pthread_cond_broadcast(&cond));
    pthread_mutex_lock(&mutex);
    TELL(pthread_cond_timedwait(&cond, &mutex, &limit));
    TELL(pthread_mutex_trylock(&mutex)); /* it has it again */
    TELL(pthread_cond_timedwait(&cond, &mutex, &(struct timespec){ 0, 1000000000 }));
    TELL(pthread_cond_timedwait(&cond, &mutex, &(struct timespec){ 0, -1 }));
    pthread_mutex_unlock(&mutex);

    close_door();
    for (int i = 0; i < 6; i++)
        start(&all[i], wait_at_door, NULL);
    wait_until_waiting(6);
    SAY("before: %d", woken);
    let_all_in();
    join_all(all, 6);
    SAY("after: %d", woken);

    TELL(pthread_condattr_init(&attributes));
    TELL(pthread_condattr_getclock(&attributes, &clock));
    SAY("clock %d", (int)clock);
    TELL(pthread_condattr_setclock(&attributes, CLOCK_PROCESS_CPUTIME_ID));
    TELL(pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC));
    TELL(pthread_condattr_getpshared(&attributes, &shared));
    SAY("shared %d", shared);
    TELL(pthread_condattr_setpshared(&attributes, 77));
    TELL_OURS("ENOTSUP", pthread_condattr_setpshared(&attributes, PTHREAD_PROCESS_SHARED));
    TELL(pthread_condattr_destroy(&attributes));
    TELL(pthread_cond_init(&other, &attributes));
    limit = after_us(CLOCK_MONOTONIC, 20000);

    const int64_t begin = now_us();

    init_kind(&recursive, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_lock(&recursive);
    TELL(pthread_cond_timedwait(&other, &recursive, &limit));
    TELL(pthread_mutex_unlock(&recursive));
    SAY("it waited: %d", now_us() - begin >= 19000);
    TELL(pthread_cond_destroy(&other));
    TELL(pthread_cond_wait(&cond, &recursive)); /* which it doesn't have */
}

/* ---- The end of a wait against its limit ---- */

static int of_timed, of_patient; /* waits that a signal ended */
static bool patient_waits, all_over;

/* It waits without a limit beside one with a limit. */
static void *wait_patiently(void *data)
{
    pthread_mutex_lock(&mutex);
    while (!all_over) {
        patient_waits = true;
        pthread_cond_broadcast(&belt.has_room); /* so that the next round begins */
        pthread_cond_wait(&cond, &mutex);
        patient_waits = false;
        of_patient++;
    }
    pthread_mutex_unlock(&mutex);
    return data;
}

static void *wait_with_limit(void *data)
{
    const struct timespec limit = after_us(CLOCK_REALTIME, (intptr_t)data);

    pthread_mutex_lock(&mutex);

    const int e = pthread_cond_timedwait(&cond, &mutex, &limit);

    MUST(e == 0 || e == ETIMEDOUT);
    of_timed += e == 0;
    pthread_mutex_unlock(&mutex);
    return NULL;
}

static void wait_for_patient(int signals)
{
    const struct timespec late = after(20000);

    while (!patient_waits || of_timed + of_patient < signals)
        MUST(pthread_cond_timedwait(&belt.has_room, &mutex, &late) == 0);
}

/* Each signal comes at about the moment when one of two waits ends by its limit, and must end one of them. */
static void limits(int races)
{
    pthread_t patient, timed;
    unsigned random = 1;

    of_timed = of_patient = 0;
    start(&patient, wait_patiently, NULL);
    for (int i = 0; i < races; i++) {
        const int64_t limit = i % 3 * 700;

        pthread_mutex_lock(&mutex);
        wait_for_patient(i);
        pthread_mutex_unlock(&mutex);
        start(&timed, wait_with_limit, (void *)(intptr_t)limit);
        random = random * 1103515245 + 12345;
        for (const int64_t end = now_us() + limit + (random >> 16) % 300; now_us() < end;)
            ;
        pthread_cond_signal(&cond);
        MUST(pthread_join(timed, NULL) == 0);
    }
    pthread_mutex_lock(&mutex);
    wait_for_patient(races);
    MUST(of_timed + of_patient == races);
    all_over = true;
    pthread_cond_signal(&cond);
    pthread_mutex_unlock(&mutex);
    MUST(pthread_join(patient, NULL) == 0);
}

/* ---- Starting and ending ---- */

static __attribute__((noinline)) void leave_deep(int depth, void *result)
{
    volatile char mine[32];

    mine[depth] = 1;
    if (depth > 0)
        leave_deep(depth - 1, result);
    else if (mine[0])
        pthread_exit(result);
    mine[0] = mine[depth];
}

static void *exit_deep(void *data)
{
    leave_deep(3, data);
    return NULL;
}

static int ended;

static void *sleep_and_count(void *data)
{
    sleep_for(20);
    __atomic_fetch_add(&ended, 1, __ATOMIC_SEQ_CST);
    return data;
}

static int once_runs;
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void run_once(void)
{
    sleep_for(20);
    once_runs++;
}

static void *do_once(void *data)
{
    MUST(pthread_once(&once, run_once) == 0 && once_runs == 1);
    return data;
}

static void *wait_for_mutex(void *data)
{
    pthread_mutex_lock(&mutex);
    pthread_mutex_unlock(&mutex);
    return data;
}

static void endings(void)
{
    const pthread_t own = pthread_self();
    pthread_attr_t detached;
    struct timespec limit;
    pthread_t thread, all[4];
    void *result;
    int local;

    start(&thread, give_back, &local);
    TELL(pthread_join(thread, &result));
    SAY("its result: %d", result == &local);
    SAY("itself: %d, another: %d", pthread_equal(own, pthread_self()) != 0, pthread_equal(own, thread) != 0);
    TELL(pthread_join(own, NULL));

    start(&thread, exit_deep, &local);
    sleep_for(20); /* it has ended before the join */
    TELL(pthread_join(thread, &result));
    SAY("its result: %d", result == &local);

    MUST(pthread_attr_init(&detached) == 0 && pthread_attr_setdetachstate(&detached, PTHREAD_CREATE_DETACHED) == 0);
    TELL(pthread_create(&thread, &detached, sleep_and_count, NULL));
    TELL(pthread_join(thread, NULL));
    TELL(pthread_detach(thread));
    start(&thread, sleep_and_count, NULL);
    TELL(pthread_detach(thread));
    for (int i = 0; i < 2000 && __atomic_load_n(&ended, __ATOMIC_SEQ_CST) < 2; i++)
        sleep_for(1);
    SAY("ended: %d", ended);
    start(&thread, give_back, NULL);
    sleep_for(20);
    TELL(pthread_detach(thread)); /* after its end */

    pthread_mutex_lock(&mutex);
    start(&thread, wait_for_mutex, &local);
    TELL(pthread_tryjoin_np(thread, &result));
    limit = after(10);
    TELL(pthread_timedjoin_np(thread, &result, &limit));
    pthread_mutex_unlock(&mutex);
    limit = after(20000);
    TELL(pthread_timedjoin_np(thread, &result, &limit));
    SAY("its result: %d", result == &local);

    for (int i = 0; i < 4; i++)
        start(&all[i], do_once, NULL);
    join_all(all, 4);
    SAY("once: %d", once_runs);
    TELL(pthread_atfork(NULL, NULL, NULL));
}

/* ---- Attributes and names ---- */

static _Alignas(16) char given_stack[16384 + 16];

static void *is_in_given(void *data)
{
#if defined ON_LINUX || defined __riscv /* in the emulator a thread has another stack than the one that it was given */
    MUST((char *)&data >= given_stack && (char *)&data < given_stack + sizeof given_stack);
#endif
    return data;
}

static void *is_in_its_stack(void *data)
{
    pthread_attr_t own;
    void *stack;
    size_t size;

    MUST(pthread_getattr_np(pthread_self(), &own) == 0 && pthread_attr_getstack(&own, &stack, &size) == 0);
    MUST((char *)&own >= (char *)stack && (char *)&own < (char *)stack + size);
    pthread_attr_destroy(&own);
    return data;
}

static void attributes(void)
{
    pthread_attr_t a;
    struct sched_param param = { .sched_priority = 77 };
    void *stack = NULL;
    size_t size = 0;
    pthread_t thread;
    int value = -1;

    TELL(pthread_attr_init(&a));
    TELL(pthread_attr_getdetachstate(&a, &value));
    SAY("detached %d", value);
    TELL(pthread_attr_setdetachstate(&a, 77));
    TELL(pthread_attr_getscope(&a, &value));
    SAY("scope %d", value);
    TELL(pthread_attr_setscope(&a, PTHREAD_SCOPE_SYSTEM));
    TELL(pthread_attr_setscope(&a, PTHREAD_SCOPE_PROCESS));
    TELL(pthread_attr_setscope(&a, 77));
    TELL(pthread_attr_getschedpolicy(&a, &value));
    SAY("policy %d", value);
    TELL(pthread_attr_setschedpolicy(&a, SCHED_OTHER));
    TELL(pthread_attr_setschedpolicy(&a, 77));
    TELL_OURS("ENOTSUP", pthread_attr_setschedpolicy(&a, SCHED_RR)); /* there is one policy */
    MUST(pthread_attr_setschedpolicy(&a, SCHED_OTHER) == 0);
    TELL(pthread_attr_getschedparam(&a, &param));
    SAY("priority %d", param.sched_priority);
    TELL(pthread_attr_setschedparam(&a, &param));
    param.sched_priority = 5;
    TELL(pthread_attr_setschedparam(&a, &param));
    TELL(pthread_attr_getinheritsched(&a, &value));
    SAY("inherits %d", value);
    TELL(pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED));
    TELL(pthread_attr_setinheritsched(&a, 77));
    TELL(pthread_attr_setguardsize(&a, 8192));
    TELL(pthread_attr_getguardsize(&a, &size));
    SAY("guard %zu", size);

    TELL(pthread_attr_setstacksize(&a, 100));
    TELL(pthread_attr_setstacksize(&a, 32768));
    TELL(pthread_attr_getstacksize(&a, &size));
    SAY("stack %zu", size);
    TELL(pthread_create(&thread, &a, is_in_its_stack, NULL));
    TELL(pthread_join(thread, NULL));
    TELL(pthread_attr_setstack(&a, given_stack, 100));
    TELL(pthread_attr_setstack(&a, given_stack + 8, 16384));
    TELL(pthread_attr_getstack(&a, &stack, &size));
    SAY("the given one: %d %zu", stack == given_stack + 8, size);
    TELL(pthread_attr_destroy(&a));

    /* The first thread's too. */
    is_in_its_stack(NULL);
    start(&thread, is_in_its_stack, NULL);
    TELL(pthread_join(thread, NULL));
}

static void *name_itself(void *data)
{
    char name[16] = "";

    MUST(pthread_getname_np(pthread_self(), name, sizeof name) == 0);
    SAY("its name at first: %s", name);
    TELL(pthread_setname_np(pthread_self(), "worker"));
    MUST(pthread_getname_np(pthread_self(), name, sizeof name) == 0);
    SAY("its name: %s", name);
    return data;
}

static void names(void)
{
    char name[16] = "";
    pthread_t thread;

    TELL(pthread_getname_np(pthread_self(), name, sizeof name));
    SAY("the program's name: %s", name);
    TELL(pthread_setname_np(pthread_self(), "first"));
    start(&thread, name_itself, NULL);
    TELL(pthread_join(thread, NULL));
    TELL(pthread_getname_np(pthread_self(), name, sizeof name));
    SAY("the name: %s", name);
    TELL(pthread_getname_np(pthread_self(), name, 3));
    TELL(pthread_setname_np(pthread_self(), "more than fifteen"));
}

/* ---- What each thread has of its own ---- */

static pthread_key_t key, other_key, again_key;
static int destroyed, destroyed_again;

static void destroy(void *value)
{
    __atomic_fetch_add(&destroyed, *(int *)value, __ATOMIC_SEQ_CST);
}

static void set_again(void *value)
{
    __atomic_fetch_add(&destroyed_again, 1, __ATOMIC_SEQ_CST);
    pthread_setspecific(again_key, value);
}

static void *keep_changing(void *data)
{
    static int numbers[5]; /* the destructor comes after this function */
    const int number = (int)(intptr_t)data;

    MUST(errno == 0 && !pthread_getspecific(key) && !pthread_getspecific(other_key));
    for (int i = 0; i < 2000; i++) {
        errno = number * 10000 + i;
        pthread_setspecific(other_key, (void *)(intptr_t)(number * 10000 + i));
        if (i % 100 == 0)
            sleep_for(1);
        MUST(errno == number * 10000 + i);
        MUST(pthread_getspecific(other_key) == (void *)(intptr_t)(number * 10000 + i));
    }
    numbers[number] = number;
    MUST(pthread_setspecific(key, &numbers[number]) == 0);
    if (number == 1)
        MUST(pthread_setspecific(again_key, &numbers[number]) == 0);
    if (number % 2)
        leave_deep(2, NULL);
    return NULL;
}

static void own_values(void)
{
    pthread_key_t most[PTHREAD_KEYS_MAX];
    pthread_t all[4];
    int local, count = 0;

    TELL(pthread_key_create(&key, destroy));
    TELL(pthread_key_create(&other_key, NULL));
    TELL(pthread_key_create(&again_key, set_again));
    TELL(pthread_setspecific(other_key, &local));
    errno = 5;
    for (int i = 0; i < 4; i++)
        start(&all[i], keep_changing, (void *)(intptr_t)(i + 1));
    for (int i = 0; i < 20; i++) {
        MUST(errno == 5 && pthread_getspecific(other_key) == &local);
        sleep_for(1);
    }
    join_all(all, 4);
    SAY("errno %d, destroyed %d, and the same one %d times", errno, destroyed, destroyed_again);
    TELL(pthread_key_delete(key));
    TELL(pthread_key_delete(key));
    TELL(pthread_setspecific(key, &local));
    TELL(pthread_key_delete(other_key));
    TELL(pthread_key_create(&other_key, NULL));
    SAY("a value of an older key: %d", pthread_getspecific(other_key) != NULL);
    TELL(pthread_key_delete(other_key));
    TELL(pthread_key_delete(again_key));
    while (count < 100 && pthread_key_create(&most[count], NULL) == 0)
        count++;
    SAY("%d keys", count);
    while (count > 0)
        MUST(pthread_key_delete(most[--count]) == 0);
}

/* An old thread keeps its errno, though many others come and go. */
static void *keep_errno(void *data)
{
    errno = 77;
    wait_at_door(NULL);
    MUST(errno == 77);
    return data;
}

static void *use_errno(void *data)
{
    MUST(errno == 0 && close(-1) == -1 && errno == EBADF);
    return data;
}

static void one_after_the_other(int count)
{
    pthread_t old, thread;
    void *result;

    close_door();
    start(&old, keep_errno, NULL);
    wait_until_waiting(1);
    for (int i = 1; i <= count; i++) {
        start(&thread, use_errno, (void *)(intptr_t)i);
        MUST(pthread_join(thread, &result) == 0 && result == (void *)(intptr_t)i);
    }
    let_all_in();
    MUST(pthread_join(old, NULL) == 0);
}

/* ---- Many at once ---- */

#define AT_ONCE 12
#define MEGABYTE (1024 * 1024)

/* On the Nano more than the areas of memory protection, which malloc needs too. */
static void beside_memory(void)
{
    pthread_t all[AT_ONCE];
    char *memory = malloc(2 * MEGABYTE);

    close_door();
    MUST(memory);
    for (int i = 0; i < AT_ONCE; i++)
        start(&all[i], wait_at_door, NULL);
    wait_until_waiting(AT_ONCE);

    char *more = malloc(MEGABYTE);

    MUST(more);
    memset(memory, 1, 2 * MEGABYTE);
    memset(more, 2, MEGABYTE);
    let_all_in();
    join_all(all, AT_ONCE);
    free(memory);
    free(more);
    SAY("%d threads at once", woken);
}

static FILE *shared_file;

static void *use_library(void *data)
{
    const int number = (int)(intptr_t)data;
    char name[20];

    snprintf(name, sizeof name, "file%d", number);
    for (int i = 0; i < 50; i++) {
        unsigned char *memory = malloc((size_t)(100 + i * 50));
        const int file = open(name, O_RDWR | O_CREAT, 0644);

        MUST(memory && file >= 0);
        memset(memory, number, (size_t)(100 + i * 50));
        MUST(fprintf(shared_file, "%d of thread %d, %.1f\n", i, number, i / 2.0) > 0);
        MUST(write(file, &i, sizeof i) == sizeof i && close(file) == 0);
        for (int k = 0; k < 100 + i * 50; k++)
            MUST(memory[k] == number);
        free(memory);
    }
    MUST(unlink(name) == 0);
    return NULL;
}

static void library_together(void)
{
    pthread_t all[4];
    int next[4] = { 0 }, number, i;
    float half;

    shared_file = fopen("lines", "w+");
    MUST(shared_file);
    for (i = 0; i < 4; i++)
        start(&all[i], use_library, (void *)(intptr_t)i);
    join_all(all, 4);
    rewind(shared_file);
    while (fscanf(shared_file, "%d of thread %d, %f\n", &i, &number, &half) == 3)
        MUST(number >= 0 && number < 4 && i == next[number]++ && half * 2 == (float)i);
    SAY("whole lines: %d %d %d %d", next[0], next[1], next[2], next[3]);
    MUST(feof(shared_file) && fclose(shared_file) == 0 && unlink("lines") == 0);
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

#include "c/thread-record.h"

static pthread_t main_number;

static void *go_on_alone(void *data)
{
    void *result = NULL;

    MUST(pthread_join(main_number, &result) == 0 && result == &main_number);
    sleep_for(50);
    b2h_log("main has gone, and this goes on");
    return data;
}

static void main_leaves(void)
{
    pthread_t thread;

    main_number = pthread_self();
    start(&thread, go_on_alone, NULL);
    start(&thread, sleep_and_count, NULL);
    MUST(pthread_detach(thread) == 0);
    leave_deep(3, &main_number);
}

static void as_many_as_fit(void)
{
    pthread_attr_t small;
    pthread_t all[64];
    int count, e;

    MUST(pthread_attr_init(&small) == 0 && pthread_attr_setstacksize(&small, PTHREAD_STACK_MIN) == 0);
    for (int again = 0; again < 2; again++) {
        close_door();
        for (count = 0; (e = pthread_create(&all[count], &small, wait_at_door, NULL)) == 0; count++)
            ;
        MUST(e == EAGAIN && count == 63);
        wait_until_waiting(63);
        let_all_in();
        join_all(all, count);
    }
}

/* ---- Signals ---- */

#define SIGNALS 200

static volatile int signals_seen;
static int signals_sent;
static volatile bool sends = true;

static void signal_cond(int number)
{
    (void)number;
    signals_seen = signals_seen + 1;
    MUST(pthread_cond_signal(&cond) == 0);
}

/* As a message, which interrupts the main thread: `kill` would run the function here. */
static void *send_signals(void *data)
{
    while (sends) {
        const Error e = b2h_signal_send(getpid(), "SIGUSR1");

        MUST(e == OK || e == ERROR_TIME_LIMIT);
        signals_sent += e == OK;
        pthread_mutex_lock(&mutex); /* so that main has to wait for it now and then */
        if (signals_sent % 8 == 0)
            sleep_for(1);
        pthread_mutex_unlock(&mutex);
        sleep_for(signals_sent % 3);
    }
    return data;
}

static void *set_function(void *data)
{
    struct sigaction action = { .sa_handler = signal_cond };

    MUST(sigaction(SIGUSR1, &action, NULL) == 0); /* not in the main thread, which has started one */
    return data;
}

static void signals(void)
{
    pthread_t thread, sender;

    start(&thread, set_function, NULL);
    MUST(pthread_join(thread, NULL) == 0);
    start(&sender, send_signals, NULL);
    for (int seen = 0; seen < SIGNALS / 2; seen = signals_seen) { /* in the wait */
        pthread_mutex_lock(&mutex);
        while (signals_seen == seen) /* one that comes right here is forgotten, but another follows */
            pthread_cond_wait(&cond, &mutex);
        pthread_mutex_unlock(&mutex);
    }
    while (signals_seen < SIGNALS) { /* while it takes mutexes, free and not, and malloc */
        pthread_mutex_lock(&mutex);
        free(malloc(100));
        pthread_mutex_unlock(&mutex);
        pthread_cond_signal(&belt.has_room);
    }
    sends = false;
    MUST(pthread_join(sender, NULL) == 0);
}

/* ---- The date ---- */

#define JUMP_S 5000

static void *jump(void *data)
{
    struct timespec date;

    sleep_for(100);
    MUST(clock_gettime(CLOCK_REALTIME, &date) == 0);
    date.tv_sec += JUMP_S;
    MUST(clock_settime(CLOCK_REALTIME, &date) == 0);
    return data;
}

static void date_changes(void)
{
    const struct timespec limit = after(JUMP_S / 2 * 1000);
    const int64_t begin = now_us();
    struct timespec date;
    pthread_t thread;

    start(&thread, jump, NULL);
    pthread_mutex_lock(&mutex);

    const int e = pthread_cond_timedwait(&cond, &mutex, &limit);
    const int64_t took = now_us() - begin;

    pthread_mutex_unlock(&mutex);
    MUST(pthread_join(thread, NULL) == 0 && clock_gettime(CLOCK_REALTIME, &date) == 0);
    date.tv_sec -= JUMP_S;
    MUST(clock_settime(CLOCK_REALTIME, &date) == 0);
    MUST(e == ETIMEDOUT && took < 5000000);
}

/* ---- Threads of base2h ---- */

static void use_mutex(void *data)
{
    MUST(pthread_self() != *(pthread_t *)data && pthread_equal(pthread_self(), pthread_self()));
    pthread_mutex_lock(&mutex); /* the main thread has it */
    sum = sum + 1;
    pthread_cond_signal(&cond);
    pthread_mutex_unlock(&mutex);
}

static void others_threads(void)
{
    pthread_t own = pthread_self();

    sum = 0;
    for (int i = 0; i < 70; i++) { /* more than there are places */
        int number;

        pthread_mutex_lock(&mutex);
        MUST(b2h_thread_start(use_mutex, &own, &number) == OK);
        if (i % 10 == 0)
            sleep_for(2);
        while (sum == i)
            pthread_cond_wait(&cond, &mutex);
        pthread_mutex_unlock(&mutex);
        MUST(b2h_thread_wait(number, 20000) == OK);
    }
}

/* ---- Ends that aren't good ---- */

static void *write_below(void *data)
{
    volatile char *below = given_stack + 4096;

    below[3] = 1; /* as a function with much in its stack would */
    return data;
}

static void overflow(void)
{
    pthread_attr_t a;
    pthread_t thread;

    MUST(pthread_attr_init(&a) == 0 && pthread_attr_setstack(&a, given_stack + 4096, 8192) == 0);
    MUST(pthread_setname_np(pthread_self(), "too-deep") == 0);
    MUST(pthread_create(&thread, &a, write_below, NULL) == 0 && pthread_join(thread, NULL) == 0);
}

static void *wait_in_join(void *data)
{
    pthread_join(*(pthread_t *)data, NULL);
    return NULL;
}

static void wait_forever(void)
{
    static pthread_t first;
    pthread_t thread;

    close_door();
    start(&first, wait_at_door, NULL);
    start(&thread, wait_in_join, &first);
    wait_until_waiting(1);
    pthread_mutex_lock(&mutex);
    start(&thread, wait_for_mutex, NULL);
    sleep_for(20);
    b2h_log("waiting");
    pthread_mutex_lock(&mutex); /* a normal one, twice */
}

/* ---- Times ---- */

static int turn; /* of two threads */

static void *take_turns(void *data)
{
    const int mine = data != NULL;

    for (int i = 0; i < rounds; i++) {
        pthread_mutex_lock(&mutex);
        while (turn != mine)
            pthread_cond_wait(&cond, &mutex);
        turn = !mine;
        pthread_cond_signal(&cond);
        pthread_mutex_unlock(&mutex);
    }
    return NULL;
}

static void log_time(const char *what, int64_t begun, int times)
{
    char line[100];

    snprintf(line, sizeof line, "%s: %.3f us", what, (double)(now_us() - begun) / times);
    b2h_log(line);
}

static void times(int count)
{
    pthread_t thread;
    volatile int seen = 0;
    int64_t begun = now_us();

    for (int i = 0; i < 100 * count; i++) {
        pthread_mutex_lock(&mutex);
        pthread_mutex_unlock(&mutex);
    }
    log_time("a free mutex, taken and given back", begun, 100 * count);

    init_kind(&recursive, PTHREAD_MUTEX_RECURSIVE);
    begun = now_us();
    for (int i = 0; i < 100 * count; i++) {
        pthread_mutex_lock(&recursive);
        pthread_mutex_unlock(&recursive);
    }
    log_time("a free recursive one", begun, 100 * count);

    begun = now_us();
    for (int i = 0; i < 100 * count; i++)
        seen = seen + errno;
    log_time("errno", begun, 100 * count);

    turn = 0;
    rounds = count;
    start(&thread, take_turns, &turn);
    begun = now_us();
    take_turns(NULL);
    MUST(pthread_join(thread, NULL) == 0);
    log_time("a turn between two threads, with a condition", begun, 2 * count);

    begun = now_us();
    add_together(10 * count);
    log_time("four threads that want one mutex, each time", begun, 40 * count);

    begun = now_us();
    for (int i = 0; i < count / 5; i++) {
        start(&thread, give_back, NULL);
        MUST(pthread_join(thread, NULL) == 0);
    }
    log_time("pthread_create and pthread_join", begun, count / 5);
}

static int only_ours(char letter, int number)
{
    switch (letter) {
    case 'a': add_together(number); break;
    case 'q': queue_of_four(number); break;
    case 'l': limits(number); break;
    case 'o': one_after_the_other(number); break;
    case 'x': main_leaves(); break;
    case 'n': as_many_as_fit(); break;
    case 's': signals(); break;
    case 'd': date_changes(); break;
    case 'b': others_threads(); break;
    case 'f': overflow(); break;
    case 'w': wait_forever(); break;
    case 'T': times(number); break;
    default: return __LINE__;
    }
    return 0;
}

#endif

int main(int argc, char **argv)
{
#ifndef ON_LINUX
    if (argc > 2)
        return only_ours(argv[1][0], atoi(argv[2]));
#endif
    (void)argc, (void)argv;
    compare_begin();
    names(); /* first, before the main thread has another name */
    kinds();
    mutex_attributes();
    conditions();
    attributes();
    endings();
    own_values();
    add_together(1000);
    queue_of_four(500);
    limits(50);
    one_after_the_other(100);
    beside_memory();
    library_together();

    pthread_attr_t a;
    pthread_t thread;

    MUST(pthread_attr_init(&a) == 0 && pthread_attr_setstack(&a, given_stack, sizeof given_stack) == 0);
    TELL(pthread_create(&thread, &a, is_in_given, NULL));
    TELL(pthread_join(thread, NULL));
    return compare_end();
}
