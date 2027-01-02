/* Uses POSIX's threads as a ported program would, in the way that the letter of the second argument says; the third is a
 * number. Returns 0, or the line of the first thing that wasn't as it should. */
#include "posix-threads.h"
#include "posix-threads-shared.h"

#define OTHER "/tmp/posix-threads-other.prog"
#define MS 1000 /* of the times here, in microseconds */
#define SIGNALS 200

/* For a thread: the first line that was wrong. */
static atomic_int wrong;
#define NEED_HERE(condition)                                         \
    do {                                                             \
        int none = 0;                                                \
        if (!(condition))                                            \
            atomic_compare_exchange_strong(&wrong, &none, __LINE__); \
    } while (0)

static int read_number(const char *text)
{
    int number = 0;

    while (*text >= '0' && *text <= '9')
        number = number * 10 + *text++ - '0';
    return number;
}

/* "text: number" in the log. */
static void log_number(const char *text, unsigned number)
{
    char line[100], digits[20];
    size_t size = 0, count = 0;

    while (*text && size < 79)
        line[size++] = *text++;
    line[size++] = ' ';
    do
        digits[count++] = (char)('0' + number % 10);
    while (number /= 10);
    while (count)
        line[size++] = digits[--count];
    log_text(line, size);
}

static void calculate_until(int64_t moment)
{
    while (clock_now() < moment)
        ;
}

static bool join_all(const pthread_t *all, int count)
{
    bool right = true;

    for (int i = 0; i < count; i++)
        right = pthread_join(all[i], NULL) == 0 && right;
    return right;
}

/* ---- Shared by the cases ---- */

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER, checking;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static volatile int sum;
static int rounds; /* the number that the test gives */
static bool open_door;

static void *wait_at_door(void *data)
{
    pthread_mutex_lock(&mutex);
    while (!open_door)
        pthread_cond_wait(&cond, &mutex);
    pthread_mutex_unlock(&mutex);
    return data;
}

/* The end of a wait against its limit: whoever wakes, at about the same moment. */

static sem_t begin, tokens;

static int64_t next_delay(unsigned *random)
{
    *random = *random * 1103515245 + 12345;
    return (*random >> 16) % (2 * MS);
}

static void *post_at_limit(void *data)
{
    unsigned random = 1;

    for (int i = 0; i < rounds; i++) {
        NEED_HERE(sem_wait(&begin) == 0);
        calculate_until(clock_now() + next_delay(&random));
        sem_post(&tokens);
    }
    return data;
}

static bool nothing_left(void)
{
    char byte;

    return !own_slot()->wake || stream_read(own_slot()->wake, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT;
}

/* ---- pthread_exit, with cleanups ---- */

static NOINLINE void leave_deep(int depth, void *result)
{
    volatile char mine[32];

    mine[depth] = 1;
    if (depth > 0)
        leave_deep(depth - 1, result);
    else if (mine[0])
        pthread_exit(result);
    mine[0] = mine[depth];
}

static atomic_int ended;

static void count_end(void *data)
{
    atomic_fetch_add(&ended, (int)(intptr_t)data);
}

static void *exit_deep(void *data)
{
    pthread_cleanup_push(count_end, (void *)10);
    pthread_cleanup_push(count_end, (void *)100);
    leave_deep(3, data);
    pthread_cleanup_pop(0);
    pthread_cleanup_pop(0);
    return NULL;
}

static int exit_cleans(void)
{
    pthread_t thread;
    void *result;
    int local;

    NEED(pthread_create(&thread, NULL, exit_deep, &local) == 0);
    sleep_ms(20); /* it has ended before the join */
    NEED(pthread_join(thread, &result) == 0 && result == &local && atomic_load(&ended) == 110);
    return 0;
}

/* ---- Semaphores ---- */

static atomic_int took;

static void *post_many(void *data)
{
    for (int i = 0; i < 2000; i++) {
        NEED_HERE(sem_post(&tokens) == 0);
        if (i % 100 == 0)
            sleep_ms(1);
    }
    return data;
}

static void *take_many(void *data)
{
    for (int i = 0; i < 2000; i++) {
        NEED_HERE(sem_wait(&tokens) == 0);
        atomic_fetch_add(&took, 1);
    }
    return data;
}

static int semaphores(int races)
{
    pthread_t all[4];

    rounds = races;
    NEED(sem_init(&tokens, 0, 2) == 0 && sem_init(&begin, 0, 0) == 0);
    NEED(sem_wait(&tokens) == 0 && sem_trywait(&tokens) == 0);
    NEED(sem_trywait(&tokens) == -1 && errno == EAGAIN);
    NEED(sem_timedwait(&tokens, clock_now() + 5 * MS) == -1 && errno == ETIMEDOUT);
    NEED(atomic_load(&tokens.count) == 0);
    for (int i = 0; i < 4; i++)
        NEED(pthread_create(&all[i], NULL, i % 2 ? post_many : take_many, NULL) == 0);
    NEED(join_all(all, 4) && atomic_load(&took) == 4000 && atomic_load(&tokens.count) == 0);

    int successes = 0;
    NEED(pthread_create(&all[0], NULL, post_at_limit, NULL) == 0);
    for (int i = 0; i < rounds; i++) {
        sem_post(&begin);
        bool came_first = sem_timedwait(&tokens, clock_now() + i % 3 * MS) == 0;
        NEED(came_first || errno == ETIMEDOUT);
        successes += came_first;
    }
    NEED(pthread_join(all[0], NULL) == 0);
    log_number("posts close to the limit that came first:", (unsigned)successes);
    while (sem_trywait(&tokens) == 0)
        successes++;
    char byte;
    NEED(successes == races && stream_read(tokens.stream, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT);
    NEED(sem_destroy(&tokens) == 0 && sem_destroy(&begin) == 0 && nothing_left());
    return atomic_load(&wrong);
}

static Stream *own_signals;
static atomic_int runs, messages;

static void post_on_signal(void)
{
    char text[64];
    size_t got;
    int before = errno;

    atomic_fetch_add(&runs, 1);
    while (stream_read(own_signals, text, sizeof text, &got, 0) == OK) {
        atomic_fetch_add(&messages, 1);
        NEED_HERE(sem_post(&tokens) == 0);
    }
    errno = before;
}

static const char *signals_path(char path[80])
{
    size_t size = 0;

    path_in(path, threads.folder, "");
    while (path[size])
        size++;
    __builtin_memcpy(path + size - sizeof "shared", "signals", sizeof "signals");
    return path;
}

static void *send_signals(void *data)
{
    char path[80];
    Stream *to;

    NEED_HERE(stream_open(signals_path(path), OPEN_WRITE, &to, 0) == OK);
    for (int i = 0; i < SIGNALS; i++) {
        NEED_HERE(stream_write(to, "x", 1, NULL, FOREVER) == OK);
        if (i % 4 == 0)
            sleep_ms(1);
        pthread_mutex_lock(&mutex); /* so that main has to wait for it now and then */
        pthread_mutex_unlock(&mutex);
    }
    return data;
}

static int post_in_signal(void)
{
    char path[80];
    pthread_t thread;

    NEED(sem_init(&tokens, 0, 0) == 0);
    NEED(stream_open(signals_path(path), OPEN_READ, &own_signals, 0) == OK);
    Error e = process_on_signal(post_on_signal);
    if (e == ERROR_NOT_SUPPORTED) /* a kernel without memory protection */
        return 0;
    NEED(e == OK && pthread_create(&thread, NULL, send_signals, NULL) == 0);
    errno = 9;
    int taken = 0;
    while (atomic_load(&messages) < SIGNALS) {
        NEED(pthread_mutex_lock(&mutex) == 0 && errno == 9);
        sum = sum + 1;
        NEED(pthread_mutex_unlock(&mutex) == 0);
        if (sum % 16 == 0) {
            if (sem_timedwait(&tokens, clock_now() + MS) == 0)
                taken++;
            else
                NEED(errno == EINTR || errno == ETIMEDOUT);
            errno = 9;
        }
    }
    NEED(pthread_join(thread, NULL) == 0);
    while (sem_trywait(&tokens) == 0)
        taken++;
    log_number("200 signals; times that their function ran:", (unsigned)atomic_load(&runs));
    NEED(taken == SIGNALS && atomic_load(&tokens.count) == 0 && nothing_left());
    return atomic_load(&wrong);
}

/* ---- Two programs ---- */

static bool start_other(const char *how, int *number)
{
    const char *args[] = { "posix-threads-other", how, NULL };

    return process_start(&(ProcessDescription){ .path = OTHER, .args = args }, number) == OK;
}

/* The kernel's test sees how it ended. */
static bool other_ends(int number)
{
    char path[80] = "/proc/", digits[12];
    size_t size = 6, count = 0;
    Database *db;

    for (int rest = number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    while (count)
        path[size++] = digits[--count];
    path[size] = '\0';
    for (int i = 0; i < 5000; i++) {
        Error e = db_open(path, OPEN_READ, &db, NULL, 0);

        if (e != OK)
            return e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE;
        db_close(db);
        sleep_ms(1);
    }
    return false;
}

static int two_programs(void)
{
    sem_t *mine, *other;
    Block *block;
    int number, count = 0;
    size_t got;

    NEED(!sem_open(SEMAPHORE_FIRST, 0, 0) && errno == ENOENT);
    NEED((mine = sem_open(SEMAPHORE_FIRST, O_CREAT | O_EXCL, 1)) != NULL);
    NEED((other = sem_open(SEMAPHORE_OTHER, O_CREAT, 0)) != NULL);
    NEED(!sem_open(SEMAPHORE_FIRST, O_CREAT | O_EXCL, 1) && errno == EEXIST);
    NEED(block_open(COUNT_PATH, OPEN_WRITE, &block) == OK);
    NEED(block_write(block, 0, &count, sizeof count, NULL) == OK);
    NEED(start_other("t", &number));
    for (int i = 0; i < TURNS; i++)
        NEED(sem_wait(mine) == 0 && add_one(block, 2 * i) && sem_post(other) == 0);
    NEED(sem_wait(mine) == 0 && other_ends(number));
    NEED(block_read(block, 0, &count, sizeof count, &got) == OK && count == 2 * TURNS);

    /* It crashes with the turn, and this one goes on. */
    NEED(start_other("c", &number) && sem_post(other) == 0 && other_ends(number));
    NEED(sem_trywait(mine) == -1 && errno == EAGAIN && sem_trywait(other) == -1);
    NEED(sem_timedwait(mine, clock_now() + 20 * MS) == -1 && errno == ETIMEDOUT);
    NEED(sem_post(mine) == 0 && sem_wait(mine) == 0);

    /* Without its name it goes on for who has it. */
    NEED(sem_unlink(SEMAPHORE_FIRST) == 0 && sem_unlink(SEMAPHORE_OTHER) == 0);
    NEED(sem_unlink(SEMAPHORE_FIRST) == -1 && errno == ENOENT);
    NEED(!sem_open(SEMAPHORE_FIRST, 0, 0) && errno == ENOENT);
    NEED(sem_post(mine) == 0 && sem_wait(mine) == 0);
    NEED(sem_close(mine) == 0 && sem_close(other) == 0);
    return 0;
}

/* ---- Cancelling ---- */

static Stream *empty;
static atomic_int cleaned, stage;

static void clean_condition(void *data)
{
    (void)data;
    NEED_HERE(pthread_mutex_trylock(&checking) == EBUSY && pthread_mutex_unlock(&checking) == 0);
    atomic_fetch_add(&cleaned, 1);
}

static void clean(void *data)
{
    (void)data;
    /* It may wait here without being cancelled again. */
    pthread_mutex_lock(&mutex);
    NEED_HERE(pthread_cond_timedwait(&cond, &mutex, clock_now() + 2 * MS) == ETIMEDOUT);
    pthread_mutex_unlock(&mutex);
    atomic_fetch_add(&cleaned, 1);
}

static void *cancelled_in_condition(void *data)
{
    pthread_mutex_lock(&checking);
    pthread_cleanup_push(clean_condition, data);
    atomic_store(&stage, 1);
    for (;;)
        pthread_cond_wait(&cond, &checking);
    pthread_cleanup_pop(1);
    return NULL;
}

static void *cancelled_in_read(void *data)
{
    char byte;

    pthread_cleanup_push(clean, data);
    atomic_store(&stage, 1);
    NEED_HERE(read_or_cancel(empty, &byte, 1) == 1 && byte == 'r'); /* that one arrives */
    atomic_store(&stage, 2);
    read_or_cancel(empty, &byte, 1);
    NEED_HERE(false);
    pthread_cleanup_pop(0);
    return NULL;
}

static void *cancelled_in_semaphore(void *data)
{
    pthread_cleanup_push(clean, data);
    atomic_store(&stage, 1);
    sem_wait(&tokens);
    NEED_HERE(false);
    pthread_cleanup_pop(0);
    return NULL;
}

static void *cancelled_in_join(void *data)
{
    pthread_cleanup_push(clean, NULL);
    atomic_store(&stage, 1);
    pthread_join((pthread_t)(uintptr_t)data, NULL);
    NEED_HERE(false);
    pthread_cleanup_pop(0);
    return NULL;
}

/* It has no wait until the test says that it has gone on. */
static void *cancelled_later(void *data)
{
    static volatile unsigned number;

    pthread_cleanup_push(clean, data);
    atomic_store(&stage, 1);
    while (atomic_load(&stage) == 1)
        number = number * 33 + 7;
    atomic_store(&stage, 3);
    sem_wait(&tokens);
    NEED_HERE(false);
    pthread_cleanup_pop(0);
    return NULL;
}

static void wait_stage(int number)
{
    while (atomic_load(&stage) < number)
        sleep_ms(1);
}

static bool is_cancelled(pthread_t thread, int cleanups)
{
    void *result = NULL;

    return pthread_join(thread, &result) == 0 && result == PTHREAD_CANCELED && atomic_load(&cleaned) == cleanups;
}

static int cancelling(void)
{
    pthread_t thread, joined;

    pthread_mutex_init(&checking, PTHREAD_MUTEX_ERRORCHECK);
    NEED(sem_init(&tokens, 0, 0) == 0 && new_stream('e', 0, &empty) == OK);
    NEED(pthread_cancel(0) == ESRCH);
    /* At once and after a while: before its wait, or in it. */
    for (int i = 0; i < 20; i++) {
        int ms = i % 2 * 5, before = atomic_load(&cleaned);

        atomic_store(&stage, 0);
        NEED(pthread_create(&thread, NULL, cancelled_in_condition, NULL) == 0);
        wait_stage(1);
        sleep_ms((uint32_t)ms);
        NEED(pthread_cancel(thread) == 0 && pthread_cancel(thread) == 0 && is_cancelled(thread, before + 1));
        NEED(pthread_mutex_trylock(&checking) == 0 && pthread_mutex_unlock(&checking) == 0);

        atomic_store(&stage, 0);
        NEED(pthread_create(&thread, NULL, cancelled_in_read, NULL) == 0);
        wait_stage(1);
        sleep_ms((uint32_t)ms);
        write_byte(empty, 'r');
        wait_stage(2);
        sleep_ms((uint32_t)ms);
        NEED(pthread_cancel(thread) == 0 && is_cancelled(thread, before + 2));

        atomic_store(&stage, 0);
        NEED(pthread_create(&thread, NULL, cancelled_in_semaphore, NULL) == 0);
        wait_stage(1);
        sleep_ms((uint32_t)ms);
        NEED(pthread_cancel(thread) == 0 && is_cancelled(thread, before + 3));
        NEED(atomic_load(&tokens.count) == 0);
    }
    int before = atomic_load(&cleaned);

    atomic_store(&stage, 0);
    NEED(pthread_create(&thread, NULL, cancelled_later, NULL) == 0);
    wait_stage(1);
    NEED(pthread_cancel(thread) == 0);
    sleep_ms(20);
    NEED(atomic_load(&cleaned) == before && atomic_load(&stage) == 1); /* it goes on */
    atomic_store(&stage, 2);
    NEED(is_cancelled(thread, before + 1) && atomic_load(&stage) == 3);

    atomic_store(&stage, 0);
    open_door = false;
    NEED(pthread_create(&joined, NULL, wait_at_door, NULL) == 0);
    NEED(pthread_create(&thread, NULL, cancelled_in_join, (void *)(uintptr_t)joined) == 0);
    wait_stage(1);
    sleep_ms(5);
    NEED(pthread_cancel(thread) == 0 && is_cancelled(thread, before + 2));
    pthread_mutex_lock(&mutex);
    open_door = true;
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&mutex);
    NEED(pthread_join(joined, NULL) == 0); /* it can still be joined */

    for (int i = 0; i < SLOTS; i++) {
        char byte;
        Stream *wake = threads.slots[i].wake;

        NEED(!wake || stream_read(wake, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT);
    }
    return atomic_load(&wrong);
}

int main(int argc, char **argv)
{
    threads_init();
    if (argc < 3)
        return __LINE__;
    int number = read_number(argv[2]);

    switch (argv[1][0]) {
    case 'e': return exit_cleans();
    case 's': return semaphores(number);
    case 'h': return post_in_signal();
    case 'p': return two_programs();
    case 'c': return cancelling();
    }
    return __LINE__;
}
