/* The other locks of posix.1, semaphores, cancelling, the signals of each thread and C11's threads, compared with Linux
 * (posix-compare.h). Without arguments: all that is compared. With a letter, and a number for how many times: what only
 * we have, or what takes many turns. test/kernel/posix-more-threads.c starts it. */
#ifndef ON_LINUX
#include "posix-more-threads-linux.h"
#define ITSELF "/tmp/posix-more-threads.prog"
#endif
#include "posix-compare.h"

#include "posix-children.h"

#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdint.h>
#include <sys/select.h>
#include <sys/uio.h>
#include <threads.h>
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

static struct timespec after_us(int64_t us)
{
    struct timespec now;

    MUST(clock_gettime(CLOCK_REALTIME, &now) == 0);
    us += now.tv_nsec / 1000;
    return (struct timespec){ now.tv_sec + (time_t)(us / 1000000), (long)(us % 1000000) * 1000 };
}

static struct timespec after(int ms)
{
    return after_us(ms * INT64_C(1000));
}

static const struct timespec past = { 0, 0 }, no_time = { 0, 1000000000 };

static void start(pthread_t *thread, void *(*run)(void *), void *data)
{
    MUST(pthread_create(thread, NULL, run, data) == 0);
}

static void join_all(const pthread_t *all, int count)
{
    for (int i = 0; i < count; i++)
        MUST(pthread_join(all[i], NULL) == 0);
}

static int add(int *number, int more)
{
    return __atomic_add_fetch(number, more, __ATOMIC_SEQ_CST);
}

static int get(int *number)
{
    return __atomic_load_n(number, __ATOMIC_SEQ_CST);
}

static void set(int *number, int to)
{
    __atomic_store_n(number, to, __ATOMIC_SEQ_CST);
}

static void wait_until_is(int *number, int wanted)
{
    for (int ms = 0; get(number) < wanted; ms++) {
        MUST(ms < 20000);
        sleep_for(1);
    }
}

static int rounds; /* of what runs now */
static int came;   /* how many threads are where the case wants them */

/* ---- Read-write locks ---- */

static pthread_rwlock_t shelf = PTHREAD_RWLOCK_INITIALIZER;
static int pages[2]; /* always the same, but while one writes */
static int reading, most_reading;

static void *try_others_lock(void *data)
{
    struct timespec soon = after(10);

    if (data) { /* it is read */
        TELL(pthread_rwlock_tryrdlock(&shelf));
        TELL(pthread_rwlock_unlock(&shelf));
        TELL(pthread_rwlock_timedrdlock(&shelf, &soon));
        TELL(pthread_rwlock_unlock(&shelf));
    } else {
        TELL(pthread_rwlock_tryrdlock(&shelf));
        TELL(pthread_rwlock_timedrdlock(&shelf, &soon));
        TELL(pthread_rwlock_timedrdlock(&shelf, &past));
    }
    TELL(pthread_rwlock_trywrlock(&shelf));
    TELL(pthread_rwlock_timedwrlock(&shelf, &soon));
    TELL(pthread_rwlock_timedwrlock(&shelf, &no_time));
    return NULL;
}

static void *write_once(void *data)
{
    add(&came, 1);
    MUST(pthread_rwlock_wrlock(&shelf) == 0);
    add(&came, 1);
    MUST(pthread_rwlock_unlock(&shelf) == 0);
    return data;
}

static void *read_and_write(void *data)
{
    for (int i = 0; i < rounds; i++)
        if ((i + (intptr_t)data) % 4 == 0) {
            MUST(pthread_rwlock_wrlock(&shelf) == 0);
            pages[0]++;
            if (i % 64 == 0)
                sleep_for(1);
            pages[1]++;
            MUST(pthread_rwlock_unlock(&shelf) == 0);
        } else {
            MUST(pthread_rwlock_rdlock(&shelf) == 0);

            const int now = add(&reading, 1);

            if (now > get(&most_reading))
                set(&most_reading, now);
            MUST(pages[0] == pages[1]);
            if (i % 64 == 1)
                sleep_for(1);
            add(&reading, -1);
            MUST(pthread_rwlock_unlock(&shelf) == 0);
        }
    return NULL;
}

static void read_and_write_together(int times)
{
    pthread_t all[4];

    pages[0] = pages[1] = most_reading = 0;
    rounds = times;
    for (intptr_t i = 0; i < 4; i++)
        start(&all[i], read_and_write, (void *)i);
    join_all(all, 4);
    MUST(pages[0] == times && pages[1] == times && most_reading > 1);
    MUST(pthread_rwlock_trywrlock(&shelf) == 0 && pthread_rwlock_unlock(&shelf) == 0);
}

static void read_write_locks(void)
{
    pthread_rwlockattr_t attributes;
    pthread_rwlock_t other;
    pthread_t thread;
    int shared = -1;

    TELL(pthread_rwlock_rdlock(&shelf));
    TELL(pthread_rwlock_rdlock(&shelf));
    TELL(pthread_rwlock_trywrlock(&shelf));
    start(&thread, try_others_lock, &shelf);
    TELL(pthread_join(thread, NULL));

    set(&came, 0);
    start(&thread, write_once, NULL);
    wait_until_is(&came, 1);
    sleep_for(20);
    TELL(pthread_rwlock_rdlock(&shelf)); /* though one waits to write */
    for (int i = 0; i < 3; i++) {
        SAY("has written: %d", get(&came) - 1);
        TELL(pthread_rwlock_unlock(&shelf));
    }
    TELL(pthread_join(thread, NULL));

    TELL(pthread_rwlock_wrlock(&shelf));
    TELL(pthread_rwlock_wrlock(&shelf));
    TELL(pthread_rwlock_rdlock(&shelf));
    TELL(pthread_rwlock_tryrdlock(&shelf));
    TELL(pthread_rwlock_trywrlock(&shelf));
    start(&thread, try_others_lock, NULL);
    TELL(pthread_join(thread, NULL));
    TELL(pthread_rwlock_unlock(&shelf));
    TELL(pthread_rwlock_timedrdlock(&shelf, &past)); /* free, so the limit doesn't count */
    TELL(pthread_rwlock_unlock(&shelf));
    TELL(pthread_rwlock_timedwrlock(&shelf, &past));
    TELL(pthread_rwlock_unlock(&shelf));
    TELL(pthread_rwlock_timedrdlock(&shelf, &no_time)); /* but it must be a time */

    TELL(pthread_rwlockattr_init(&attributes));
    TELL(pthread_rwlockattr_getpshared(&attributes, &shared));
    SAY("shared %d", shared);
    TELL(pthread_rwlockattr_setpshared(&attributes, PTHREAD_PROCESS_PRIVATE));
    TELL(pthread_rwlockattr_setpshared(&attributes, 77));
    TELL(pthread_rwlock_init(&other, &attributes));
    TELL_OURS("ENOTSUP", pthread_rwlockattr_setpshared(&attributes, PTHREAD_PROCESS_SHARED)); /* nothing has needed it */
    TELL(pthread_rwlockattr_destroy(&attributes));
    TELL(pthread_rwlock_wrlock(&other));
    TELL(pthread_rwlock_unlock(&other));
    TELL(pthread_rwlock_destroy(&other));
}

/* ---- Barriers and spin locks ---- */

static pthread_barrier_t barrier;
static int serial;

static void *meet(void *data)
{
    for (int i = 0; i < rounds; i++) {
        add(&came, 1);

        const int e = pthread_barrier_wait(&barrier);

        MUST(e == 0 || e == PTHREAD_BARRIER_SERIAL_THREAD);
        MUST(get(&came) >= (i + 1) * 3); /* nobody goes on before all have come */
        if (e)
            add(&serial, 1);
    }
    return data;
}

static void meet_together(int times)
{
    pthread_t all[3];

    MUST(pthread_barrier_init(&barrier, NULL, 3) == 0);
    rounds = times;
    set(&came, 0);
    set(&serial, 0);
    for (int i = 0; i < 3; i++)
        start(&all[i], meet, NULL);
    join_all(all, 3);
    MUST(came == 3 * times && serial == times && pthread_barrier_destroy(&barrier) == 0);
}

static pthread_spinlock_t spin;
static volatile int sum;

static void *add_spinning(void *data)
{
    for (int i = 0; i < rounds; i++) {
        MUST(pthread_spin_lock(&spin) == 0);

        const int before = sum;

        if (i % 128 == 0)
            sleep_for(1);
        sum = before + 1;
        MUST(pthread_spin_unlock(&spin) == 0);
    }
    return data;
}

static void spin_together(int times)
{
    pthread_t all[4];

    MUST(pthread_spin_init(&spin, PTHREAD_PROCESS_PRIVATE) == 0);
    sum = 0;
    rounds = times;
    for (int i = 0; i < 4; i++)
        start(&all[i], add_spinning, NULL);
    join_all(all, 4);
    MUST(sum == 4 * times && pthread_spin_trylock(&spin) == 0 && pthread_spin_destroy(&spin) == 0);
}

static void barriers_and_spins(void)
{
    pthread_barrierattr_t attributes;
    int shared = -1;

    TELL(pthread_barrier_init(&barrier, NULL, 0));
    TELL(pthread_barrier_init(&barrier, NULL, 1));
    SAY("alone: %d", pthread_barrier_wait(&barrier));
    TELL(pthread_barrier_destroy(&barrier));
    TELL(pthread_barrierattr_init(&attributes));
    TELL(pthread_barrierattr_getpshared(&attributes, &shared));
    SAY("shared %d", shared);
    TELL(pthread_barrierattr_setpshared(&attributes, PTHREAD_PROCESS_PRIVATE));
    TELL(pthread_barrierattr_setpshared(&attributes, 77));
    TELL_OURS("ENOTSUP", pthread_barrierattr_setpshared(&attributes, PTHREAD_PROCESS_SHARED));
    TELL(pthread_barrierattr_destroy(&attributes));

    TELL(pthread_spin_init(&spin, PTHREAD_PROCESS_PRIVATE));
    TELL(pthread_spin_lock(&spin));
    TELL(pthread_spin_trylock(&spin));
    TELL(pthread_spin_unlock(&spin));
    TELL(pthread_spin_trylock(&spin));
    TELL(pthread_spin_unlock(&spin));
    TELL(pthread_spin_destroy(&spin));
    TELL_OURS("ENOTSUP", pthread_spin_init(&spin, PTHREAD_PROCESS_SHARED));
}

/* ---- Semaphores ---- */

static sem_t tokens, begin_round;
static int took;

static void *post_many(void *data)
{
    for (int i = 0; i < rounds; i++) {
        MUST(sem_post(&tokens) == 0);
        if (i % 100 == 0)
            sleep_for(1);
    }
    return data;
}

static void *take_many(void *data)
{
    for (int i = 0; i < rounds; i++) {
        MUST(sem_wait(&tokens) == 0);
        add(&took, 1);
    }
    return data;
}

static int value_of(sem_t *sem)
{
    int value = -1;

    MUST(sem_getvalue(sem, &value) == 0);
    return value;
}

static void post_and_take(int times)
{
    pthread_t all[4];

    MUST(sem_init(&tokens, 0, 0) == 0);
    rounds = times;
    set(&took, 0);
    for (int i = 0; i < 4; i++)
        start(&all[i], i % 2 ? post_many : take_many, NULL);
    join_all(all, 4);
    MUST(took == 2 * times && value_of(&tokens) == 0 && sem_destroy(&tokens) == 0);
}

static void *post_at_limit(void *data)
{
    unsigned random = 1;

    for (int i = 0; i < rounds; i++) {
        MUST(sem_wait(&begin_round) == 0);
        random = random * 1103515245 + 12345;
        for (const int64_t end = now_us() + (random >> 16) % 2000; now_us() < end;)
            ;
        MUST(sem_post(&tokens) == 0);
    }
    return data;
}

/* Each post comes at about the moment when the wait ends by its limit, and none is lost. */
static void limits(int races)
{
    pthread_t thread;
    int got = 0;

    MUST(sem_init(&tokens, 0, 0) == 0 && sem_init(&begin_round, 0, 0) == 0);
    rounds = races;
    start(&thread, post_at_limit, NULL);
    for (int i = 0; i < races; i++) {
        const struct timespec limit = after(i % 3);

        MUST(sem_post(&begin_round) == 0);

        const bool came_first = sem_timedwait(&tokens, &limit) == 0;

        MUST(came_first || errno == ETIMEDOUT);
        got += came_first;
    }
    MUST(pthread_join(thread, NULL) == 0);
    while (sem_trywait(&tokens) == 0)
        got++;
    MUST(got == races && sem_destroy(&tokens) == 0 && sem_destroy(&begin_round) == 0);
}

static void semaphores(void)
{
    struct timespec soon = after(10);
    _Alignas(8) char memory[sizeof(sem_t) + 4];
    sem_t *other = (sem_t *)(void *)(memory + 4); /* as in a struct, after an int */

    CALL(sem_init(&tokens, 0, (unsigned)SEM_VALUE_MAX + 1));
    CALL_OURS("-1 ENOTSUP", sem_init(&tokens, 1, 0)); /* nothing has needed it */
    CALL(sem_init(&tokens, 0, SEM_VALUE_MAX));
    CALL(sem_post(&tokens)); /* it is full */
    CALL(sem_destroy(&tokens));
    CALL(sem_init(&tokens, 0, 2));
    CALL(sem_wait(&tokens));
    SAY("value %d", value_of(&tokens));
    CALL(sem_timedwait(&tokens, &past)); /* it has one, so the limit doesn't count */
    CALL(sem_trywait(&tokens));
    CALL(sem_timedwait(&tokens, &soon));
    CALL(sem_timedwait(&tokens, &past));
    CALL(sem_timedwait(&tokens, &no_time));
    CALL(sem_post(&tokens));
    SAY("value %d", value_of(&tokens));
    CALL(sem_timedwait(&tokens, &no_time));
    CALL(sem_destroy(&tokens));
#ifndef ON_LINUX
    memset(memory, 0x55, sizeof memory);
#endif
    CALL(sem_init(other, 0, 1));
    CALL(sem_wait(other));
    CALL(sem_trywait(other));
#ifndef ON_LINUX
    MUST(memcmp(memory, "UUUU", 4) == 0);
#endif
}

static char names[2][40]; /* of this program only */

static const char *how_it_opened(const sem_t *semaphore)
{
    return semaphore == SEM_FAILED ? error_name() : "it opened";
}

static void named_semaphores(void)
{
    struct timespec soon = after(10);
    char long_name[300] = "/";
    sem_t *one, *again, *other;

    snprintf(names[0], sizeof names[0], "/posix-one-%d", (int)getpid());
    memset(long_name + 1, 'x', sizeof long_name - 2);
    SAY("not there: %s", how_it_opened(sem_open(names[0], 0)));
    SAY("no name: %s", how_it_opened(sem_open("/", O_CREAT, 0600, 0)));
    SAY("a folder: %s", how_it_opened(sem_open("/a/b", O_CREAT, 0600, 0)));
    SAY("too long: %d", sem_open(long_name, O_CREAT, 0600, 0) == SEM_FAILED);
    SAY("too much: %s", how_it_opened(sem_open(names[0], O_CREAT, 0600, (unsigned)SEM_VALUE_MAX + 1)));
    one = sem_open(names[0], O_CREAT | O_EXCL, 0600, 2);
    MUST(one != SEM_FAILED);
    SAY("again: %s", how_it_opened(sem_open(names[0], O_CREAT | O_EXCL, 0600, 2)));
    again = sem_open(names[0], O_CREAT, 0600, 7); /* it is there, so its value stays */
    SAY("the same: %d %d", again == one, sem_open(names[0], 0) == one);
    CALL(sem_wait(one));
    CALL(sem_timedwait(one, &soon));
    CALL(sem_trywait(one));
    CALL(sem_timedwait(one, &soon));
    CALL(sem_timedwait(one, &no_time));
    CALL(sem_close(again));
    CALL(sem_close(one));
    CALL(sem_post(one));
    CALL(sem_wait(one));

    CALL(sem_unlink(names[0]));
    CALL(sem_unlink(names[0]));
    SAY("gone: %s", how_it_opened(sem_open(names[0], 0)));
    other = sem_open(names[0], O_CREAT | O_EXCL, 0600, 1); /* another one, with the same name */
    MUST(other != SEM_FAILED);
    SAY("another: %d", other != one);
    CALL(sem_trywait(one));
    CALL(sem_trywait(other));
    CALL(sem_post(one)); /* who has it open keeps it */
    CALL(sem_wait(one));
    CALL(sem_close(one));
    CALL(sem_close(other));
    CALL(sem_unlink(names[0]));
}

/* ---- Cancelling ---- */

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER, checking = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int ends[2], full[2]; /* pipes: one is always empty, and the other full */
static pthread_t sleeper;
static int cleaned;

/* It may wait here without being cancelled again. */
static void clean(void *data)
{
    const struct timespec soon = after(2);

    (void)data;
    MUST(pthread_mutex_lock(&mutex) == 0);
    MUST(pthread_cond_timedwait(&cond, &mutex, &soon) == ETIMEDOUT);
    MUST(pthread_mutex_unlock(&mutex) == 0);
    sleep_for(1);
    add(&cleaned, 1);
}

static void clean_mutex(void *data)
{
    (void)data;
    MUST(pthread_mutex_trylock(&checking) == EBUSY && pthread_mutex_unlock(&checking) == 0);
}

static void wait_in_condition(void)
{
    pthread_mutex_lock(&checking);
    pthread_cleanup_push(clean_mutex, NULL);
    for (;;)
        pthread_cond_wait(&cond, &checking);
    pthread_cleanup_pop(1);
}

static void wait_in_condition_with_limit(void)
{
    const struct timespec late = after(20000);

    pthread_mutex_lock(&checking);
    pthread_cleanup_push(clean_mutex, NULL);
    pthread_cond_timedwait(&cond, &checking, &late);
    pthread_cleanup_pop(1);
}

static void wait_in_semaphore(void)
{
    sem_wait(&tokens);
}

static void wait_in_semaphore_with_limit(void)
{
    const struct timespec late = after(20000);

    sem_timedwait(&tokens, &late);
}

static void wait_in_named(void)
{
    sem_t *named = sem_open(names[1], O_CREAT, 0600, 0);

    MUST(named != SEM_FAILED);
    sem_wait(named);
}

static void wait_in_join(void)
{
    pthread_join(sleeper, NULL);
}

static void wait_in_read(void)
{
    char byte;

    read(ends[0], &byte, 1);
}

static void wait_in_readv(void)
{
    char bytes[2];

    readv(ends[0], (struct iovec[]){ { bytes, 1 }, { bytes + 1, 1 } }, 2);
}

static void wait_in_write(void)
{
    write(full[1], "x", 1);
}

static void wait_in_nanosleep(void)
{
    sleep_for(20000);
}

static void wait_in_clock_nanosleep(void)
{
    const struct timespec late = after(20000);

    clock_nanosleep(CLOCK_REALTIME, TIMER_ABSTIME, &late, NULL);
}

static void wait_in_sleep(void)
{
    sleep(20);
}

static void wait_in_poll(void)
{
    poll(&(struct pollfd){ .fd = ends[0], .events = POLLIN }, 1, -1);
}

static void wait_in_select(void)
{
    fd_set set;

    FD_ZERO(&set);
    FD_SET(ends[0], &set);
    select(ends[0] + 1, &set, NULL, NULL, NULL);
}

static void wait_in_sigwait(void)
{
    sigset_t set;
    int number;

    sigemptyset(&set);
    sigaddset(&set, SIGUSR2);
    sigwait(&set, &number);
}

static void wait_in_pause(void)
{
    pause();
}

static void wait_in_sigsuspend(void)
{
    sigset_t set;

    sigemptyset(&set);
    sigsuspend(&set);
}

static void wait_in_waitpid(void)
{
    int status;

    waitpid(-1, &status, 0);
}

static const struct {
    const char *name;
    void (*wait)(void);
} places[] = {
#define PLACE(name) { #name, name }
    PLACE(wait_in_condition), PLACE(wait_in_condition_with_limit), PLACE(wait_in_semaphore),
    PLACE(wait_in_semaphore_with_limit), PLACE(wait_in_named), PLACE(wait_in_join), PLACE(wait_in_read),
    PLACE(wait_in_readv), PLACE(wait_in_write), PLACE(wait_in_nanosleep), PLACE(wait_in_clock_nanosleep),
    PLACE(wait_in_sleep), PLACE(wait_in_poll), PLACE(wait_in_select), PLACE(wait_in_sigwait), PLACE(wait_in_pause),
    PLACE(wait_in_sigsuspend), PLACE(wait_in_waitpid),
#undef PLACE
};
#define PLACE_COUNT ((int)(sizeof places / sizeof places[0]))

static int may_go; /* the thread has been cancelled already */

static void *be_cancelled(void *data)
{
    const int place = (int)(intptr_t)data / 2;
    const bool before = (intptr_t)data % 2;

    pthread_cleanup_push(clean, NULL);
    add(&came, 1);
    while (before && !get(&may_go)) /* no call that may be cancelled */
        sched_yield();
    places[place].wait();
    MUST(!"it went on");
    pthread_cleanup_pop(0);
    return NULL;
}

static void *wait_until_told(void *data)
{
    wait_until_is(&may_go, 2);
    return data;
}

static const char *result_name(void *result)
{
    return result == PTHREAD_CANCELED ? "cancelled" : result ? "something" : "nothing";
}

/* Cancelled before the wait, or in it. */
static const char *cancel_in(int place, bool before)
{
    pthread_t thread;
    void *result = NULL;

    set(&came, 0);
    set(&may_go, 0);
    start(&thread, be_cancelled, (void *)(intptr_t)(place * 2 + before));
    wait_until_is(&came, 1);
    if (!before)
        sleep_for(10);

    const int64_t begun = now_us();

    MUST(pthread_cancel(thread) == 0);
    set(&may_go, 1);
    MUST(pthread_join(thread, &result) == 0);
    MUST(now_us() - begun < 2000000);
    return result_name(result);
}

static void fill_pipe(void)
{
    char many[4096] = "";

    MUST(pipe(ends) == 0 && pipe(full) == 0 && fcntl(full[1], F_SETFL, O_NONBLOCK) == 0);
    while (write(full[1], many, sizeof many) > 0)
        ;
    while (write(full[1], many, 1) > 0)
        ;
    MUST(errno == EAGAIN && fcntl(full[1], F_SETFL, 0) == 0);
}

static pid_t start_sleeping_child(void)
{
    char *const args[] = { CHILD, "wait", NULL };
    pid_t child;

    MUST(posix_spawn(&child, CHILD, NULL, NULL, args, environ) == 0);
    return child;
}

static void cancel_everywhere(void)
{
    const pid_t child = start_sleeping_child();

    snprintf(names[1], sizeof names[1], "/posix-two-%d", (int)getpid());
    fill_pipe();
    MUST(sem_init(&tokens, 0, 0) == 0);
    start(&sleeper, wait_until_told, NULL);
    for (int i = 0; i < PLACE_COUNT; i++) {
        set(&cleaned, 0);

        const char *during = cancel_in(i, false), *before = cancel_in(i, true);

        SAY("%s: %s, %s, cleaned %d", places[i].name, during, before, cleaned);
        MUST(pthread_mutex_trylock(&checking) == 0 && pthread_mutex_unlock(&checking) == 0);
    }
    SAY("tokens: %d", value_of(&tokens));
    MUST(sem_destroy(&tokens) == 0 && sem_unlink(names[1]) == 0);
    set(&may_go, 2);
    TELL(pthread_join(sleeper, NULL)); /* another one was cancelled in its join */
    MUST(kill(child, SIGKILL) == 0);
    SAY("the child: %s", end_of(child));
    for (int i = 0; i < 2; i++)
        MUST(close(ends[i]) == 0 && close(full[i]) == 0);
}

static void *cancel_later(void *data)
{
    int state = -1, type = -1;
    char byte = 0;

    (void)data;
    TELL(pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &state));
    SAY("state %d", state);
    TELL(pthread_setcancelstate(77, NULL));
    TELL(pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, &type));
    SAY("type %d", type);
    TELL(pthread_setcanceltype(PTHREAD_CANCEL_DEFERRED, &type));
    SAY("type %d", type);
    TELL(pthread_setcanceltype(77, NULL));
    add(&came, 1);
    wait_until_is(&may_go, 1); /* it sleeps, and isn't cancelled */
    pthread_testcancel();
    SAY("it read %d", (int)read(ends[0], &byte, 1));
    MUST(pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, &state) == 0 && state == PTHREAD_CANCEL_DISABLE);
    pthread_testcancel(); /* before it prints, which on Linux is a place for it too */
    SAY("it went on");
    return NULL;
}

static void *read_first(void *data)
{
    char byte = 0;

    (void)data;
    MUST(read(ends[0], &byte, 1) == 1 && byte == 'r'); /* that one arrives */
    add(&came, 1);
    read(ends[0], &byte, 1);
    MUST(!"it went on");
    return NULL;
}

static void say_number(void *data)
{
    SAY("cleanup %d", (int)(intptr_t)data);
}

static void leave_with(void *result)
{
    pthread_cleanup_push(say_number, (void *)3);
    pthread_exit(result);
    pthread_cleanup_pop(0);
}

static void set_value(void *value)
{
    SAY("the value %d comes after the cleanups", (int)(intptr_t)value);
}

static pthread_key_t key;

static void *exit_with_cleanups(void *data)
{
    MUST(pthread_setspecific(key, (void *)9) == 0);
    pthread_cleanup_push(say_number, (void *)1);
    pthread_cleanup_push(say_number, (void *)2);
    pthread_cleanup_push(say_number, (void *)77);
    pthread_cleanup_pop(0);
    pthread_cleanup_push(say_number, (void *)4);
    pthread_cleanup_pop(1);
    leave_with(data);
    pthread_cleanup_pop(0);
    pthread_cleanup_pop(0);
    return NULL;
}

static void *cancel_itself(void *data)
{
    MUST(pthread_cancel(pthread_self()) == 0); /* it goes on */
    pthread_testcancel();
    return data;
}

static void *return_late(void *data)
{
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, NULL);
    add(&came, 1);
    wait_until_is(&may_go, 1);
    return data;
}

static void cancelling(void)
{
    pthread_t thread;
    void *result;
    int local;

    MUST(pipe(ends) == 0);
    set(&came, 0);
    set(&may_go, 0);
    start(&thread, cancel_later, NULL);
    wait_until_is(&came, 1);
    TELL(pthread_cancel(thread));
    TELL(pthread_cancel(thread));
    sleep_for(20);
    MUST(write(ends[1], "x", 1) == 1);
    set(&may_go, 1);
    TELL(pthread_join(thread, &result));
    SAY("%s", result_name(result));

    set(&came, 0);
    start(&thread, read_first, NULL);
    sleep_for(10);
    MUST(write(ends[1], "r", 1) == 1);
    wait_until_is(&came, 1);
    sleep_for(10);
    TELL(pthread_cancel(thread));
    TELL(pthread_join(thread, &result));
    SAY("%s", result_name(result));
    MUST(close(ends[0]) == 0 && close(ends[1]) == 0);

    MUST(pthread_key_create(&key, set_value) == 0);
    start(&thread, exit_with_cleanups, &local);
    TELL(pthread_join(thread, &result));
    SAY("its result: %d", result == &local);
    MUST(pthread_key_delete(key) == 0);

    start(&thread, cancel_itself, NULL);
    TELL(pthread_join(thread, &result));
    SAY("%s", result_name(result));

    set(&came, 0);
    set(&may_go, 0);
    start(&thread, return_late, &local); /* it returns before it looks */
    wait_until_is(&came, 1);
    TELL(pthread_cancel(thread));
    set(&may_go, 1);
    sleep_for(10);
    TELL(pthread_cancel(thread)); /* it has ended, but wasn't joined */
    TELL(pthread_join(thread, &result));
    SAY("its result: %d", result == &local);
}

/* ---- Signals ---- */

static int runs;
static pthread_t main_thread;

static void count_run(int number)
{
    (void)number;
    MUST(pthread_equal(pthread_self(), main_thread));
    add(&runs, 1);
}

static bool is_blocked(int number)
{
    sigset_t set;

    MUST(pthread_sigmask(SIG_BLOCK, NULL, &set) == 0);
    return sigismember(&set, number);
}

static void *block_all(void *data)
{
    sigset_t all, before;

    SAY("inherited: %d %d", is_blocked(SIGUSR1), is_blocked(SIGHUP));
    sigfillset(&all);
    TELL(pthread_sigmask(77, &all, NULL));
    TELL(pthread_sigmask(SIG_BLOCK, &all, &before));
    SAY("blocked: %d %d, before %d", is_blocked(SIGUSR1), is_blocked(SIGHUP), sigismember(&before, SIGUSR1));
    add(&came, 1);
    wait_until_is(&may_go, 1);
    CALL(sigprocmask(SIG_SETMASK, &before, NULL));
    SAY("blocked: %d %d", is_blocked(SIGUSR1), is_blocked(SIGHUP));
    return data;
}

static void *signal_main(void *data)
{
    sleep_for(20);
    MUST(pthread_kill(main_thread, SIGUSR1) == 0);
    return data;
}

static void *wait_for_signals(void *data)
{
    sigset_t set;
    int number = 0;

    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    sigaddset(&set, SIGHUP);
    add(&came, 1);
    TELL(sigwait(&set, &number));
    SAY("number %d", number == SIGUSR1);
    add(&came, 1);
    TELL(sigwait(&set, &number));
    SAY("number %d", number == SIGHUP);
    return data;
}

static void signals(void)
{
    struct sigaction action = { .sa_handler = count_run };
    sigset_t some, old;
    pthread_t thread;

    main_thread = pthread_self();
    MUST(sigaction(SIGUSR1, &action, NULL) == 0);
    sigemptyset(&some);
    sigaddset(&some, SIGHUP);
    MUST(pthread_sigmask(SIG_BLOCK, &some, &old) == 0);
    set(&came, 0);
    set(&may_go, 0);
    start(&thread, block_all, NULL);
    wait_until_is(&came, 1);
    SAY("ours: %d %d", is_blocked(SIGUSR1), is_blocked(SIGHUP));
    MUST(kill(getpid(), SIGUSR1) == 0); /* the worker blocks it, and we don't */
    wait_until_is(&runs, 1);
    SAY("runs %d", runs);
    set(&may_go, 1);
    TELL(pthread_join(thread, NULL));

    /* It interrupts what the main thread waits for. */
    start(&thread, signal_main, NULL);

    const int woken = nanosleep(&(struct timespec){ 20, 0 }, NULL), error = errno;

    SAY("interrupted: %d %d, runs %d", woken, error == EINTR, get(&runs));
    TELL(pthread_join(thread, NULL));
    MUST(sem_init(&tokens, 0, 0) == 0);
    start(&thread, signal_main, NULL);

    const int taken = sem_wait(&tokens), why = errno;

    SAY("interrupted: %d %d, runs %d", taken, why == EINTR, get(&runs));
    TELL(pthread_join(thread, NULL));
    action.sa_flags = SA_RESTART;
    MUST(sigaction(SIGUSR1, &action, NULL) == 0);
    start(&thread, signal_main, NULL);

    const struct timespec limit = after(200);

    CALL_OURS("-1 ETIMEDOUT", sem_timedwait(&tokens, &limit)); /* it goes on, as POSIX says of SA_RESTART */
    SAY("runs %d", get(&runs));
    TELL(pthread_join(thread, NULL));
    MUST(sem_destroy(&tokens) == 0);

    TELL(pthread_kill(pthread_self(), 0));
    TELL(pthread_kill(pthread_self(), 77777));
    TELL(pthread_kill(pthread_self(), SIGUSR1));
    SAY("runs %d", get(&runs));

    /* One thread for all signals, which all others block. */
    sigaddset(&some, SIGUSR1);
    MUST(pthread_sigmask(SIG_BLOCK, &some, NULL) == 0);
    set(&came, 0);
    start(&thread, wait_for_signals, NULL);
    wait_until_is(&came, 1);
    sleep_for(10);
    TELL(pthread_kill(thread, 0));
    MUST(kill(getpid(), SIGUSR1) == 0);
    wait_until_is(&came, 2);
    MUST(kill(getpid(), SIGHUP) == 0);
    TELL(pthread_join(thread, NULL));
    SAY("runs %d", get(&runs));
    MUST(pthread_sigmask(SIG_SETMASK, &old, NULL) == 0);
    signal(SIGUSR1, SIG_DFL);
}

/* ---- Who gets the processor ---- */

static void *calculate(void *data)
{
    for (const int64_t end = now_us() + 60000; now_us() < end;)
        ;
    add(&came, 1);
    wait_until_is(&may_go, 1);
    return data;
}

static int64_t us_of(struct timespec time)
{
    return time.tv_sec * INT64_C(1000000) + time.tv_nsec / 1000;
}

static void schedule(void)
{
    struct sched_param param = { .sched_priority = 77 };
    struct timespec used = { 0, 0 }, before, own = { 0, 0 };
    clockid_t clock;
    pthread_t thread;
    int policy = -1;

    CALL(sched_get_priority_max(SCHED_OTHER));
    CALL(sched_get_priority_min(SCHED_OTHER));
    CALL(sched_get_priority_max(77));
    CALL_OURS("-1 ENOTSUP", sched_get_priority_max(SCHED_FIFO)); /* there is one policy */
    CALL(sched_getscheduler(0));
    CALL(sched_getscheduler(-1));
    CALL(sched_getparam(0, &param));
    SAY("priority %d", param.sched_priority);
    CALL(sched_setparam(0, &param));
    CALL(sched_setscheduler(0, SCHED_OTHER, &param));
    CALL(sched_rr_get_interval(0, &used));
    SAY("a turn: %d", used.tv_sec == 0 && used.tv_nsec > 0);
    CALL(sched_yield());
    TELL(pthread_getschedparam(pthread_self(), &policy, &param));
    SAY("policy %d, priority %d", policy, param.sched_priority);
    TELL(pthread_setschedparam(pthread_self(), SCHED_OTHER, &param));
    TELL(pthread_setschedparam(pthread_self(), 77, &param));
    TELL(pthread_setschedprio(pthread_self(), 0));
    TELL(pthread_setschedprio(pthread_self(), 5));
    CALL_OURS("-1 ENOTSUP", sched_setscheduler(0, SCHED_BATCH, &param));
    CALL(sched_setscheduler(0, SCHED_OTHER, &param));
    param.sched_priority = 5;
    CALL(sched_setparam(0, &param));
    CALL(sched_setscheduler(0, 77, &param));
    TELL(pthread_setschedparam(pthread_self(), SCHED_OTHER, &param));

    set(&came, 0);
    set(&may_go, 0);
    MUST(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &before) == 0);
    start(&thread, calculate, NULL);
    TELL(pthread_getcpuclockid(thread, &clock));
    wait_until_is(&came, 1);
    CALL(clock_gettime(clock, &used));
    CALL(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &own));
    CALL(clock_getres(clock, NULL));
    SAY("it used some, and we less: %d %d", used.tv_sec > 0 || used.tv_nsec > 1000000,
        us_of(own) - us_of(before) < us_of(used));
    set(&may_go, 1);
    TELL(pthread_join(thread, NULL));
}

/* ---- C11 ---- */

static mtx_t c_mutex;
static cnd_t c_cond;
static tss_t c_key;
static once_flag c_once = ONCE_FLAG_INIT;
static int c_ready, c_destroyed, c_runs;

static void run_c_once(void)
{
    c_runs++;
}

static void destroy_c(void *value)
{
    add(&c_destroyed, *(int *)value);
}

static int c_worker(void *data)
{
    static int value = 5;
    struct timespec limit = after(10);

    call_once(&c_once, run_c_once);
    MUST(tss_get(c_key) == NULL && tss_set(c_key, &value) == thrd_success && tss_get(c_key) == &value);
    MUST(mtx_timedlock(&c_mutex, &limit) == thrd_timedout && mtx_trylock(&c_mutex) == thrd_busy);
    MUST(mtx_lock(&c_mutex) == thrd_success);
    c_ready++;
    MUST(cnd_signal(&c_cond) == thrd_success && mtx_unlock(&c_mutex) == thrd_success);
    if (data)
        thrd_exit(-7);
    return 42;
}

static void c11(void)
{
    struct timespec limit, zero = { 0, 1000000 };
    thrd_t thread;
    int result = 0;

#define SAY_C(call) SAY("%s: %d", #call, call)
    SAY_C(mtx_init(&c_mutex, mtx_recursive | mtx_timed) == thrd_success);
    SAY_C(mtx_lock(&c_mutex) == thrd_success);
    SAY_C(mtx_trylock(&c_mutex) == thrd_success);
    SAY_C(mtx_unlock(&c_mutex) == thrd_success);
    SAY_C(mtx_unlock(&c_mutex) == thrd_success);
    mtx_destroy(&c_mutex);
    SAY_OURS("a wrong type: 1", "a wrong type: %d", mtx_init(&c_mutex, 77) == thrd_error); /* glibc takes it */
    SAY_C(mtx_init(&c_mutex, mtx_timed) == thrd_success);
    SAY_C(cnd_init(&c_cond) == thrd_success);
    SAY_C(tss_create(&c_key, destroy_c) == thrd_success);
    call_once(&c_once, run_c_once);
    for (int i = 0; i < 2; i++) {
        mtx_lock(&c_mutex);
        SAY_C(thrd_create(&thread, c_worker, i ? &limit : NULL) == thrd_success);
        SAY_C(thrd_equal(thread, thrd_current()) != 0);
        sleep_for(40);
        while (c_ready == i)
            MUST(cnd_wait(&c_cond, &c_mutex) == thrd_success);
        mtx_unlock(&c_mutex);
        SAY_C(thrd_join(thread, &result) == thrd_success);
        SAY("result %d", result);
    }
    limit = after(10);
    mtx_lock(&c_mutex);
    SAY_C(cnd_timedwait(&c_cond, &c_mutex, &limit) == thrd_timedout);
    SAY_C(mtx_trylock(&c_mutex) == thrd_busy);
    mtx_unlock(&c_mutex);
    SAY_C(cnd_broadcast(&c_cond) == thrd_success);
    SAY_C(thrd_sleep(&zero, NULL));
    thrd_yield();
    SAY("once %d, destroyed %d", c_runs, c_destroyed);
    tss_delete(c_key);
    cnd_destroy(&c_cond);
    mtx_destroy(&c_mutex);
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

#define SEMAPHORE_FIRST "/turn-first"
#define SEMAPHORE_OTHER "/turn-other"
#define TURNS 300

/* In two steps, which are only right if the turns are. */
static void add_one(int file, int expected)
{
    int count;

    MUST(pread(file, &count, sizeof count, 0) == sizeof count && count == expected);
    count++;
    MUST(pwrite(file, &count, sizeof count, 0) == sizeof count);
}

static int start_other(const char *how)
{
    return start_itself("P", how, 0, 1);
}

static void other_program(bool must_crash)
{
    sem_t *mine = sem_open(SEMAPHORE_OTHER, 0), *first = sem_open(SEMAPHORE_FIRST, 0);
    const int file = open("/tmp/posix-turns", O_RDWR);

    MUST(mine != SEM_FAILED && first != SEM_FAILED && file >= 0);
    if (must_crash) {
        MUST(sem_wait(mine) == 0);
        for (;;)
            pause();
    }
    for (int i = 0; i < TURNS; i++) {
        MUST(sem_wait(mine) == 0);
        add_one(file, 2 * i + 1);
        MUST(sem_post(first) == 0);
    }
}

static void two_programs(void)
{
    const int zero = 0, file = open("/tmp/posix-turns", O_RDWR | O_CREAT | O_TRUNC, 0644);
    sem_t *mine = sem_open(SEMAPHORE_FIRST, O_CREAT | O_EXCL, 0600, 1);
    sem_t *other = sem_open(SEMAPHORE_OTHER, O_CREAT, 0600, 0);
    int child, value, count;
    B2hEnd end;

    MUST(mine != SEM_FAILED && other != SEM_FAILED && write(file, &zero, sizeof zero) == sizeof zero);
    child = start_other("turns");
    for (int i = 0; i < TURNS; i++) {
        MUST(sem_wait(mine) == 0);
        add_one(file, 2 * i);
        MUST(sem_post(other) == 0);
    }
    MUST(sem_wait(mine) == 0 && result_of_child(child) == 0);
    MUST(pread(file, &count, sizeof count, 0) == sizeof count && count == 2 * TURNS);

    /* It is ended by force with the turn, and this one goes on. */
    child = start_other("crash");
    MUST(sem_post(other) == 0);
    for (int ms = 0; sem_trywait(other) == 0; ms++) { /* until the other one has it */
        MUST(ms < 20000 && sem_post(other) == 0);
        sleep_for(1);
    }
    MUST(b2h_process_end(child) == OK && b2h_process_wait(child, &end, 20000) == OK && end.how == B2H_STOPPED);

    const struct timespec soon = after(20);

    MUST(sem_trywait(mine) == -1 && errno == EAGAIN && sem_trywait(other) == -1);
    MUST(sem_timedwait(mine, &soon) == -1 && errno == ETIMEDOUT);
    MUST(sem_post(mine) == 0 && sem_wait(mine) == 0);
    MUST(sem_getvalue(mine, &value) == -1 && errno == ENOSYS && sem_destroy(mine) == -1);

    MUST(sem_unlink(SEMAPHORE_FIRST) == 0 && sem_unlink(SEMAPHORE_OTHER) == 0);
    MUST(sem_close(mine) == 0 && sem_close(other) == 0 && sem_close(&tokens) == -1);

    /* The most that one can have. */
    MUST(sem_open(SEMAPHORE_FIRST, O_CREAT, 0600, 4097) == SEM_FAILED && errno == EINVAL);
    mine = sem_open(SEMAPHORE_FIRST, O_CREAT, 0600, 4096);
    MUST(mine != SEM_FAILED && sem_post(mine) == -1 && errno == EOVERFLOW);
    for (count = 0; sem_trywait(mine) == 0; count++)
        ;
    MUST(count == 4096 && sem_unlink(SEMAPHORE_FIRST) == 0 && sem_close(mine) == 0);
    MUST(close(file) == 0 && unlink("/tmp/posix-turns") == 0);
}

/* At the moment of each cancelling the thread begins to wait, waits, or takes what has just come. */
static int given, lost;

static void *take_tokens(void *data)
{
    for (;;) {
        MUST(sem_wait(&tokens) == 0);
        add(&took, 1);
    }
    return data;
}

static void *read_bytes(void *data)
{
    char byte;

    for (;;) {
        MUST(read(ends[0], &byte, 1) == 1);
        add(&took, 1);
    }
    return data;
}

static void cancel_races(int races)
{
    unsigned random = 1;
    pthread_t thread;
    void *result;
    char byte;

    MUST(sem_init(&tokens, 0, 0) == 0 && pipe2(ends, O_NONBLOCK) == 0 && fcntl(ends[0], F_SETFL, 0) == 0);
    for (int i = 0; i < races; i++) {
        const bool by_read = i % 2;

        start(&thread, by_read ? read_bytes : take_tokens, NULL);
        for (int k = 0; k < 3; k++) {
            random = random * 1103515245 + 12345;
            for (const int64_t end = now_us() + (random >> 16) % 300; now_us() < end;)
                ;
            MUST(by_read ? write(ends[1], "x", 1) == 1 : sem_post(&tokens) == 0);
            given++;
        }
        MUST(pthread_cancel(thread) == 0 && pthread_join(thread, &result) == 0 && result == PTHREAD_CANCELED);
    }
    while (sem_trywait(&tokens) == 0)
        lost++;
    MUST(fcntl(ends[0], F_SETFL, O_NONBLOCK) == 0);
    while (read(ends[0], &byte, 1) == 1)
        lost++;
    MUST(took + lost == given && sem_destroy(&tokens) == 0 && close(ends[0]) == 0 && close(ends[1]) == 0);
}

/* A write of which a part is in says so, and the next call ends the thread. */
static int written;

static void *write_much(void *data)
{
    static char much[10000];
    const ssize_t size = write(ends[1], much, sizeof much);

    MUST(size > 0 && size < (ssize_t)sizeof much);
    set(&written, (int)size);
    pthread_testcancel();
    return data;
}

static void *print_much(void *data)
{
    static char much[10000];
    FILE *file = data;

    MUST(setvbuf(file, NULL, _IONBF, 0) == 0);
    memset(much, 'x', sizeof much);
    MUST(fwrite(much, 1, sizeof much, file) == sizeof much); /* not cancelled: the file would stay locked */
    add(&came, 1);
    pthread_testcancel();
    return NULL;
}

static void cancel_writes(void)
{
    char bytes[1000];
    pthread_t thread;
    void *result;
    int got = 0;

    MUST(pipe(ends) == 0);
    start(&thread, write_much, NULL);
    sleep_for(50);
    MUST(pthread_cancel(thread) == 0 && pthread_join(thread, &result) == 0 && result == PTHREAD_CANCELED);
    while (got < written) {
        const ssize_t size = read(ends[0], bytes, sizeof bytes);

        MUST(size > 0);
        got += (int)size;
    }
    MUST(got == written);

    FILE *file = fdopen(ends[1], "w");

    MUST(file);
    set(&came, 0);
    start(&thread, print_much, file);
    sleep_for(50);
    MUST(pthread_cancel(thread) == 0);
    for (got = 0; got < 10000;) {
        const ssize_t size = read(ends[0], bytes, sizeof bytes);

        MUST(size > 0);
        got += (int)size;
    }
    MUST(pthread_join(thread, &result) == 0 && result == PTHREAD_CANCELED && came == 1);
    MUST(fputc('y', file) == 'y' && fclose(file) == 0 && close(ends[0]) == 0);
}

static void *wait_for_child(void *data)
{
    add(&came, 1);
    system(ITSELF " short"); /* it outlives the shell for a moment */
    return data;
}

static void *once_cancelled(void *data)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;

    pthread_once(&once, data ? run_c_once : wait_in_nanosleep);
    return data;
}

static void *ignore_signal(void *data)
{
    MUST(pthread_kill(*(pthread_t *)data, SIGUSR1) == ENOTSUP); /* functions run only in the main thread */
    return NULL;
}

static void use_numbers(void *data)
{
    *(pthread_t *)data = pthread_self();
    set(&came, 1);
    wait_until_is(&may_go, 1);
    pthread_testcancel();
}

static void rare_cases(void)
{
    pthread_t thread, other;
    void *result;
    int number, status, file = open("/dev/null", O_RDWR);

    /* The shell that `system` started ends too. */
    MUST(pipe(ends) == 0 && dup2(ends[0], 0) == 0 && file >= 0);
    set(&came, 0);
    start(&thread, wait_for_child, NULL);
    wait_until_is(&came, 1);
    sleep_for(200);
    MUST(pthread_cancel(thread) == 0 && pthread_join(thread, &result) == 0 && result == PTHREAD_CANCELED);
    MUST(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD);

    /* pthread_once whose function was cancelled hasn't run. */
    start(&thread, once_cancelled, NULL);
    sleep_for(10);
    MUST(pthread_cancel(thread) == 0 && pthread_join(thread, &result) == 0 && result == PTHREAD_CANCELED);
    c_runs = 0;
    start(&thread, once_cancelled, &file);
    MUST(pthread_join(thread, NULL) == 0 && c_runs == 1);

    set(&may_go, 0);
    start(&thread, wait_until_told, NULL);
    start(&other, ignore_signal, &thread);
    MUST(pthread_join(other, NULL) == 0);
    set(&may_go, 2);
    MUST(pthread_join(thread, NULL) == 0);
    MUST(pthread_kill(thread, 0) == ESRCH && pthread_cancel(thread) == ESRCH);

    /* One of base2h can't be cancelled. */
    set(&came, 0);
    set(&may_go, 0);
    MUST(b2h_thread_start(use_numbers, &other, &number) == OK);
    wait_until_is(&came, 1);
    MUST(pthread_cancel(other) == ENOTSUP);
    set(&may_go, 1);
    MUST(b2h_thread_wait(number, 20000) == OK && close(file) == 0);
}

/* The main thread, in a queue. */
static void *cancel_main(void *data)
{
    void *result = NULL;

    sleep_for(20);
    MUST(pthread_cancel(main_thread) == 0 && pthread_join(main_thread, &result) == 0 && result == PTHREAD_CANCELED);
    MUST(get(&cleaned) == 1);
    b2h_log("main was cancelled, and this goes on");
    return data;
}

static void main_is_cancelled(void)
{
    pthread_t thread;

    main_thread = pthread_self();
    MUST(sem_init(&tokens, 0, 0) == 0);
    start(&thread, cancel_main, NULL);
    pthread_cleanup_push(clean, NULL);
    sem_wait(&tokens);
    pthread_cleanup_pop(0);
    MUST(!"it went on");
}

/* ---- Times ---- */

static void log_time(const char *what, int64_t begun, int times)
{
    char line[100];

    snprintf(line, sizeof line, "%s: %.3f us", what, (double)(now_us() - begun) / times);
    b2h_log(line);
}

static void *time_reads(void *data)
{
    const int file = open("/tmp/posix-times", O_RDWR | O_CREAT | O_TRUNC, 0644), times = 10 * rounds;
    char line[80], byte;
    int pair[2];

    MUST(file >= 0 && pipe(pair) == 0);

    int64_t begun = now_us();

    for (int i = 0; i < times; i++)
        MUST(read(file, &byte, 1) == 0);
    snprintf(line, sizeof line, "%s: a read at the end of a file", (char *)data);
    log_time(line, begun, times);
    begun = now_us();
    for (int i = 0; i < times; i++)
        MUST(write(pair[1], "x", 1) == 1);
    snprintf(line, sizeof line, "%s: a write in a pipe", (char *)data);
    log_time(line, begun, times);
    begun = now_us();
    for (int i = 0; i < times; i++)
        MUST(read(pair[0], &byte, 1) == 1);
    snprintf(line, sizeof line, "%s: a read of a pipe that has something", (char *)data);
    log_time(line, begun, times);
    MUST(close(pair[0]) == 0 && close(pair[1]) == 0 && close(file) == 0 && unlink("/tmp/posix-times") == 0);
    return NULL;
}

static int others[2];

static void *answer(void *data)
{
    char byte;

    for (int i = 0; i < rounds; i++)
        MUST(read(ends[0], &byte, 1) == 1 && write(others[1], "x", 1) == 1);
    return data;
}

static void time_turns(const char *what)
{
    pthread_t thread;
    char byte;

    MUST(pipe(ends) == 0 && pipe(others) == 0);
    start(&thread, answer, NULL);

    const int64_t begun = now_us();

    for (int i = 0; i < rounds; i++)
        MUST(write(ends[1], "x", 1) == 1 && read(others[0], &byte, 1) == 1);
    log_time(what, begun, 2 * rounds);
    MUST(pthread_join(thread, NULL) == 0);
    for (int i = 0; i < 2; i++)
        MUST(close(ends[i]) == 0 && close(others[i]) == 0);
}

static int yields, flag;

static void *raise_flag(void *data)
{
    set(&flag, 1);
    return data;
}

static void times(int count)
{
    static char itself[] = "main", another[] = "another";
    pthread_t thread;
    int64_t begun;

    rounds = count / 10; /* a pipe has room for 4,096 */
    time_reads(itself);
    start(&thread, time_reads, another);
    MUST(pthread_join(thread, NULL) == 0);
    time_turns("a byte to another thread through a pipe");

    MUST(sem_init(&tokens, 0, 0) == 0);
    begun = now_us();
    for (int i = 0; i < 100 * count; i++)
        MUST(sem_post(&tokens) == 0 && sem_wait(&tokens) == 0);
    log_time("sem_post and sem_wait", begun, 100 * count);
    begun = now_us();
    for (int i = 0; i < 100 * count; i++)
        MUST(pthread_rwlock_rdlock(&shelf) == 0 && pthread_rwlock_unlock(&shelf) == 0);
    log_time("a free read-write lock, read and given back", begun, 100 * count);
    begun = now_us();
    for (int i = 0; i < 100 * count; i++)
        sched_yield();
    log_time("sched_yield", begun, 100 * count);
    for (int i = 0; i < 20; i++) { /* how long until a thread that is ready gets its turn */
        set(&flag, 0);
        begun = now_us();
        start(&thread, raise_flag, NULL);
        while (!get(&flag)) {
            sched_yield();
            yields++;
        }
        MUST(pthread_join(thread, NULL) == 0);
    }

    char line[80];

    snprintf(line, sizeof line, "sched_yield until another thread had its turn: %d times", yields / 20);
    b2h_log(line);
}

static int only_ours(char letter, const char *more)
{
    const int number = atoi(more);

    switch (letter) {
    case 'r': read_and_write_together(number); break;
    case 'm': meet_together(number); break;
    case 'i': spin_together(number); break;
    case 's': post_and_take(number); break;
    case 'l': limits(number); break;
    case 'c': cancel_races(number); break;
    case 'p': two_programs(); break;
    case 'P': other_program(*more == 'c'); break;
    case 'u': cancel_writes(); break;
    case 'o': rare_cases(); break;
    case 'x': main_is_cancelled(); break;
    case 'T': times(number); break;
    default: return __LINE__;
    }
    return 0;
}

#endif

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "wait") == 0) /* the child */
        for (;;)
            pause();
#ifndef ON_LINUX
    if (argc == 2 && strcmp(argv[1], "short") == 0) {
        sleep_for(600);
        return 0;
    }
    if (argc > 2)
        return only_ours(argv[1][0], argv[2]);
#endif
    (void)argc, (void)argv;
    compare_begin();
    children_begin();
    read_write_locks();
    barriers_and_spins();
    semaphores();
    named_semaphores();
    cancelling();
    cancel_everywhere();
    signals();
    schedule();
    c11();
    read_and_write_together(200);
    meet_together(50);
    spin_together(200);
    post_and_take(200);
    limits(50);
    children_end();
    return compare_end();
}
