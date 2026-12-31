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

/* ---- The register that the library counts on, without the library ---- */

#ifdef __riscv
static atomic_int kept; /* threads whose tp was always theirs */
static Stream *signals;
static atomic_int signals_seen;
static atomic_bool handler_saw_other;

static inline uintptr_t read_tp(void)
{
    uintptr_t tp;

    __asm__ volatile("mv %0, tp" : "=r"(tp));
    return tp;
}

static void raw_thread(void *data)
{
    uintptr_t own = (uintptr_t)data;
    bool same = true;

    __asm__ volatile("mv tp, %0" : : "r"(own));
    for (int i = 0; i < 1000; i++)
        same = same && thread_number() > 1 && read_tp() == own;
    for (int i = 0; i < 20; i++) {
        sleep_ms(1);
        same = same && read_tp() == own;
    }
    for (int64_t end = clock_now() + 1000 * MS; same && clock_now() < end;)
        for (int i = 0; i < 10000; i++)
            same = same && read_tp() == own;
    if (same)
        atomic_fetch_add(&kept, 1);
}

static void raw_signal(void)
{
    char text[64];
    size_t got;

    if (read_tp() != 0x1234)
        atomic_store(&handler_saw_other, true);
    while (stream_read(signals, text, sizeof text, &got, 0) == OK)
        atomic_fetch_add(&signals_seen, 1);
}

static int register_kept(void)
{
    char path[80];
    Stream *to;

    size_t size = 0;
    while (threads.folder[size])
        size++;
    threads.folder[size - (sizeof "/shared" - 1)] = '\0'; /* nothing else needs it here */
    path_in(path, threads.folder, "signals");
    NEED(stream_open(path, OPEN_READ, &signals, 0) == OK);
    Error e = process_on_signal(raw_signal);
    NEED(e == OK || e == ERROR_NOT_SUPPORTED);
    NEED(stream_open(path, OPEN_WRITE, &to, 0) == OK);
    __asm__ volatile("mv tp, %0" : : "r"(0x1234));
    NEED(thread_start("one", raw_thread, (void *)0x5678, 4096, NULL) == OK);
    NEED(thread_start("two", raw_thread, (void *)0x9abc, 4096, NULL) == OK);
    for (int i = 1; i <= 50; i++) {
        NEED(stream_write(to, "x", 1, NULL, FOREVER) == OK || e == OK);
        for (int64_t end = clock_now() + 5 * MS; clock_now() < end;)
            NEED(read_tp() == 0x1234);
    }
    for (int i = 0; i < 3000 && atomic_load(&kept) < 2; i++)
        sleep_ms(1);
    NEED(read_tp() == 0x1234 && atomic_load(&kept) == 2 && !atomic_load(&handler_saw_other));
    NEED(e != OK || atomic_load(&signals_seen) == 50);
    return 0;
}
#else
static int register_kept(void)
{
    return 0;
}
#endif

/* ---- Mutexes ---- */

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static volatile int sum;
static int rounds; /* the number that the test gives */

static void *add_many(void *data)
{
    (void)data;
    for (int i = 0; i < rounds; i++) {
        pthread_mutex_lock(&mutex);
        if (i == 0) /* so that the others come to wait, also on the board, whose programs have one core */
            sleep_ms(2);
        sum = sum + 1;
        pthread_mutex_unlock(&mutex);
    }
    return NULL;
}

static int add_together(int times)
{
    pthread_t all[4];

    rounds = times;
    for (int i = 0; i < 4; i++)
        NEED(pthread_create(&all[i], NULL, add_many, NULL) == 0);
    NEED(join_all(all, 4) && sum == 4 * times && atomic_load(&mutex.state) == FREE);
    return 0;
}

static pthread_mutex_t recursive, checking;

static void *use_others_mutex(void *data)
{
    (void)data;
    NEED_HERE(pthread_mutex_trylock(&recursive) == EBUSY && pthread_mutex_unlock(&recursive) == EPERM);
    NEED_HERE(pthread_mutex_trylock(&checking) == EBUSY && pthread_mutex_unlock(&checking) == EPERM);
    NEED_HERE(pthread_mutex_trylock(&mutex) == EBUSY);
    NEED_HERE(pthread_mutex_timedlock(&mutex, clock_now() + 10 * MS) == ETIMEDOUT);
    return NULL;
}

static void *take_all(void *data)
{
    (void)data;
    NEED_HERE(pthread_mutex_lock(&mutex) == 0 && pthread_mutex_lock(&recursive) == 0);
    NEED_HERE(pthread_mutex_lock(&checking) == 0 && pthread_mutex_unlock(&checking) == 0);
    NEED_HERE(pthread_mutex_unlock(&recursive) == 0 && pthread_mutex_unlock(&mutex) == 0);
    return NULL;
}

static int kinds(void)
{
    pthread_t thread;

    pthread_mutex_init(&recursive, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&checking, PTHREAD_MUTEX_ERRORCHECK);
    NEED(pthread_mutex_unlock(&checking) == EPERM && pthread_mutex_unlock(&recursive) == EPERM);
    NEED(pthread_mutex_lock(&mutex) == 0 && pthread_mutex_trylock(&mutex) == EBUSY);
    NEED(pthread_mutex_lock(&recursive) == 0 && pthread_mutex_lock(&recursive) == 0);
    NEED(pthread_mutex_trylock(&recursive) == 0);
    NEED(pthread_mutex_lock(&checking) == 0 && pthread_mutex_lock(&checking) == EDEADLK);
    NEED(pthread_mutex_trylock(&checking) == EBUSY);
    NEED(pthread_create(&thread, NULL, use_others_mutex, NULL) == 0 && pthread_join(thread, NULL) == 0);
    NEED(pthread_create(&thread, NULL, take_all, NULL) == 0);
    sleep_ms(10);
    NEED(pthread_mutex_unlock(&mutex) == 0);
    for (int i = 0; i < 3; i++) {
        sleep_ms(2);
        NEED(pthread_mutex_unlock(&recursive) == 0);
    }
    NEED(pthread_mutex_unlock(&recursive) == EPERM && pthread_mutex_unlock(&checking) == 0);
    NEED(pthread_join(thread, NULL) == 0);
    NEED(pthread_mutex_trylock(&mutex) == 0 && pthread_mutex_trylock(&recursive) == 0);
    NEED(pthread_mutex_trylock(&checking) == 0);
    return atomic_load(&wrong);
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
    (void)data;
    for (;;) {
        pthread_mutex_lock(&belt.mutex);
        while (belt.count == PLACES && belt.given < rounds)
            pthread_cond_wait(&belt.has_room, &belt.mutex);
        bool more = belt.given < rounds;
        if (more) {
            belt.things[(belt.first + belt.count++) % PLACES] = belt.given++;
            pthread_cond_signal(&belt.has_things);
        } else {
            pthread_cond_broadcast(&belt.has_room);
        }
        pthread_mutex_unlock(&belt.mutex);
        if (!more)
            return NULL;
    }
}

static void *empty_belt(void *data)
{
    (void)data;
    for (;;) {
        pthread_mutex_lock(&belt.mutex);
        while (belt.count == 0 && belt.taken < rounds)
            pthread_cond_wait(&belt.has_things, &belt.mutex);
        bool more = belt.taken < rounds;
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
        if (!more)
            return NULL;
    }
}

static int queue_of_four(int things)
{
    pthread_t all[4];

    NEED(things <= THINGS_MOST);
    rounds = things;
    for (int i = 0; i < 4; i++)
        NEED(pthread_create(&all[i], NULL, i % 2 ? fill_belt : empty_belt, NULL) == 0);
    NEED(join_all(all, 4) && belt.count == 0);
    for (int i = 0; i < things; i++)
        NEED(came[i] == 1);
    return 0;
}

static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int waiting, woken;
static bool open_door;

static void *wait_at_door(void *data)
{
    (void)data;
    pthread_mutex_lock(&mutex);
    waiting++;
    while (!open_door)
        pthread_cond_wait(&cond, &mutex);
    woken++;
    pthread_mutex_unlock(&mutex);
    return NULL;
}

static int broadcast(void)
{
    pthread_t all[6];

    NEED(pthread_cond_signal(&cond) == 0 && pthread_cond_broadcast(&cond) == 0); /* forgotten */
    pthread_mutex_lock(&mutex);
    NEED(pthread_cond_timedwait(&cond, &mutex, clock_now() + 5 * MS) == ETIMEDOUT);
    NEED(pthread_mutex_trylock(&mutex) == EBUSY); /* it has it again */
    pthread_mutex_unlock(&mutex);

    for (int i = 0; i < 6; i++)
        NEED(pthread_create(&all[i], NULL, wait_at_door, NULL) == 0);
    for (bool ready = false; !ready; sleep_ms(1)) {
        pthread_mutex_lock(&mutex);
        ready = waiting == 6;
        pthread_mutex_unlock(&mutex);
    }
    pthread_mutex_lock(&mutex);
    NEED(woken == 0);
    open_door = true;
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&mutex);
    NEED(join_all(all, 6) && woken == 6);
    return 0;
}

/* The end of a wait against its limit: whoever wakes, at about the same moment. */

static sem_t begin, tokens;
static atomic_int given; /* signals that found somebody */

static int64_t next_delay(unsigned *random)
{
    *random = *random * 1103515245 + 12345;
    return (*random >> 16) % (2 * MS);
}

static void *signal_at_limit(void *data)
{
    unsigned random = 1;

    for (int i = 0; i < rounds; i++) {
        NEED_HERE(sem_wait(&begin) == 0);
        calculate_until(clock_now() + next_delay(&random));
        if (data)
            sem_post(&tokens);
        else if (wake_one(&cond))
            atomic_fetch_add(&given, 1);
    }
    return NULL;
}

static bool nothing_left(void)
{
    char byte;

    return !own_slot()->wake || stream_read(own_slot()->wake, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT;
}

static int limits(int races)
{
    pthread_t thread;
    int successes = 0;

    rounds = races;
    NEED(sem_init(&begin, 0, 0) == 0);
    NEED(pthread_create(&thread, NULL, signal_at_limit, NULL) == 0);
    pthread_mutex_lock(&mutex);
    for (int i = 0; i < rounds; i++) {
        sem_post(&begin);
        int e = pthread_cond_timedwait(&cond, &mutex, clock_now() + i % 3 * MS);
        NEED(e == 0 || e == ETIMEDOUT);
        successes += e == 0;
    }
    NEED(pthread_join(thread, NULL) == 0);
    log_number("signals close to the limit that came first:", (unsigned)successes);
    NEED(successes == atomic_load(&given) && nothing_left());
    return atomic_load(&wrong);
}

/* ---- Starting and ending ---- */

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

static void *give_back(void *data)
{
    return data;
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

static void *sleep_and_count(void *data)
{
    sleep_ms(20);
    count_end(data);
    return NULL;
}

static atomic_int once_runs;
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void run_once(void)
{
    sleep_ms(20);
    atomic_fetch_add(&once_runs, 1);
}

static void *do_once(void *data)
{
    NEED_HERE(pthread_once(&once, run_once) == 0 && atomic_load(&once_runs) == 1);
    return data;
}

static int endings(void)
{
    pthread_t thread, all[4];
    void *result;
    int local;

    NEED(pthread_create(&thread, NULL, give_back, &local) == 0);
    NEED(pthread_join(thread, &result) == 0 && result == &local);
    NEED(pthread_join(thread, NULL) == ESRCH && pthread_detach(thread) == ESRCH); /* only once */
    NEED(pthread_join(pthread_self(), NULL) == EDEADLK && pthread_join(0, NULL) == ESRCH);

    NEED(pthread_create(&thread, NULL, exit_deep, &local) == 0);
    sleep_ms(20); /* it has ended before the join */
    NEED(pthread_join(thread, &result) == 0 && result == &local && atomic_load(&ended) == 110);

    NEED(pthread_create(&thread, &(pthread_attr_t){ .detached = true }, sleep_and_count, (void *)1000) == 0);
    NEED(pthread_join(thread, NULL) == EINVAL && pthread_detach(thread) == EINVAL);
    NEED(pthread_create(&thread, NULL, sleep_and_count, (void *)1000) == 0 && pthread_detach(thread) == 0);
    for (int i = 0; i < 2000 && atomic_load(&ended) < 2110; i++)
        sleep_ms(1);
    NEED(atomic_load(&ended) == 2110);
    NEED(pthread_create(&thread, NULL, give_back, NULL) == 0);
    sleep_ms(20);
    NEED(pthread_detach(thread) == 0); /* after its end */

    for (int i = 0; i < 4; i++)
        NEED(pthread_create(&all[i], NULL, do_once, NULL) == 0);
    NEED(join_all(all, 4));
    for (int i = 0; i < SLOTS; i++)
        NEED(threads.slots[i].number == 0 || i == 0);
    return atomic_load(&wrong);
}

static void *go_on_alone(void *data)
{
    (void)data;
    sleep_ms(50);
    LOG("main has gone, and this goes on");
    return NULL;
}

static int main_leaves(void)
{
    pthread_t thread;

    LOG(""); /* before the threads: see log_text */
    NEED(pthread_create(&thread, NULL, go_on_alone, NULL) == 0);
    NEED(pthread_create(&thread, &(pthread_attr_t){ .detached = true }, sleep_and_count, NULL) == 0);
    leave_deep(3, NULL);
    return __LINE__;
}

static int64_t own_memory(void)
{
    char path[80];
    size_t size = 0;
    int64_t memory = 0;
    Database *db;

    path_in(path, threads.folder, "");
    while (path[size])
        size++;
    __builtin_memcpy(path + size - sizeof "shared", "info", sizeof "info");
    if (db_open(path, OPEN_READ, &db, NULL, 0) == OK) {
        db_get_int(db, "memory", &memory);
        db_close(db);
    }
    return memory;
}

static bool memory_is(int64_t memory)
{
    for (int i = 0; i < 2000 && own_memory() != memory; i++)
        sleep_ms(1);
    return own_memory() == memory;
}

static int one_by_one(int times)
{
    int64_t before = own_memory();
    pthread_t thread;
    void *result;

    NEED(before > 0);
    for (int i = 1; i <= times; i++) {
        NEED(pthread_create(&thread, NULL, give_back, (void *)(intptr_t)i) == 0);
        NEED(pthread_join(thread, &result) == 0 && result == (void *)(intptr_t)i);
    }
    NEED(memory_is(before));
    return 0;
}

/* least: how many further ones there must be. */
static int as_many_as_fit(int least)
{
    pthread_t all[SLOTS];
    int64_t before = own_memory();
    int count, e;

    for (int again = 0; again < 3; again++) {
        open_door = false;
        for (count = 0; (e = pthread_create(&all[count], &(pthread_attr_t){ .stack = 8192 }, wait_at_door, NULL)) == 0;
             count++)
            ;
        NEED(e == EAGAIN && count >= least);
        pthread_mutex_lock(&mutex);
        open_door = true;
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&mutex);
        NEED(join_all(all, count));
    }
    log_number("threads at once beside the main one:", (unsigned)count);
    NEED(memory_is(before));
    return 0;
}

/* ---- What each thread has of its own ---- */

static pthread_key_t key, other_key;
static atomic_int destroyed;

static void destroy(void *value)
{
    atomic_fetch_add(&destroyed, *(int *)value);
}

static void *keep_changing(void *data)
{
    static int numbers[5]; /* the destructor comes after this function */
    int number = (int)(intptr_t)data;

    NEED_HERE(errno == 0 && !pthread_getspecific(key));
    for (int i = 0; i < 5000; i++) {
        errno = number * 10000 + i;
        pthread_setspecific(other_key, (void *)(intptr_t)(number * 10000 + i));
        if (i % 50 == 0)
            sleep_ms(0);
        if (i % 500 == 0)
            sleep_ms(1);
        NEED_HERE(errno == number * 10000 + i);
        NEED_HERE(pthread_getspecific(other_key) == (void *)(intptr_t)(number * 10000 + i));
    }
    numbers[number] = number;
    pthread_setspecific(key, &numbers[number]);
    if (number % 2)
        leave_deep(2, NULL);
    return NULL;
}

static int own_values(void)
{
    pthread_t all[4];

    NEED(pthread_key_create(&key, destroy) == 0 && pthread_key_create(&other_key, NULL) == 0);
    errno = 5;
    pthread_setspecific(other_key, &wrong);
    for (int i = 0; i < 4; i++)
        NEED(pthread_create(&all[i], NULL, keep_changing, (void *)(intptr_t)(i + 1)) == 0);
    for (int i = 0; i < 20; i++) {
        NEED(errno == 5 && pthread_getspecific(other_key) == &wrong);
        sleep_ms(1);
    }
    NEED(join_all(all, 4) && errno == 5 && atomic_load(&destroyed) == 1 + 2 + 3 + 4);
    NEED(pthread_key_delete(key) == 0 && pthread_key_delete(other_key) == 0);
    return atomic_load(&wrong);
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

    /* As in limits(). */
    int successes = 0;
    NEED(pthread_create(&all[0], NULL, signal_at_limit, &tokens) == 0);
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

/* ---- Stopped by the test ---- */

static void *wait_in_mutex(void *data)
{
    pthread_mutex_lock(&mutex);
    return data;
}

static void *wait_in_read(void *data)
{
    char byte;

    read_or_cancel(empty, &byte, 1);
    return data;
}

static void *wait_in_semaphore(void *data)
{
    sem_wait(&tokens);
    return data;
}

static void *wait_in_join(void *data)
{
    pthread_join((pthread_t)(uintptr_t)data, NULL);
    return NULL;
}

static void *wait_in_condition(void *data)
{
    pthread_mutex_lock(&checking);
    pthread_cond_wait(&cond, &checking);
    return data;
}

static int wait_forever(void)
{
    void *(*const functions[])(void *) = { wait_in_mutex, wait_in_read, wait_in_semaphore, wait_in_condition,
                                           wait_in_join };
    pthread_t thread = 0;

    NEED(sem_init(&tokens, 0, 0) == 0 && new_stream('e', 0, &empty) == OK);
    pthread_mutex_lock(&mutex);
    for (int i = 0; i < 5; i++)
        NEED(pthread_create(&thread, NULL, functions[i], (void *)(uintptr_t)thread) == 0);
    sleep_ms(50);
    LOG("waiting");
    sleep_ms(FOREVER);
    return __LINE__;
}

/* ---- Times ---- */

static int turn; /* of two threads */

static void *take_turns(void *data)
{
    int mine = data != NULL;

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

/* In nanoseconds for each. */
static void log_time(const char *what, int64_t begun, int times)
{
    unsigned us = (unsigned)(clock_now() - begun), each = (unsigned)times;

    log_number(what, us / each * 1000 + us % each * 1000 / each);
}

static int times(int count)
{
    pthread_t thread;
    Block *block;
    volatile uintptr_t seen = 0;

    int64_t begun = clock_now();
    for (int i = 0; i < 100 * count; i++) {
        pthread_mutex_lock(&mutex);
        pthread_mutex_unlock(&mutex);
    }
    log_time("ns: a free mutex, taken and given back:", begun, 100 * count);

    NEED(create_block(threads.folder, "time", 0) == OK);
    char path[80];
    NEED(block_open(path_in(path, threads.folder, "time"), OPEN_READ, &block) == OK);
    begun = clock_now();
    for (int i = 0; i < 10 * count; i++)
        NEED(res_lock(HANDLE(block), FOREVER, NULL) == OK && res_unlock(HANDLE(block)) == OK);
    log_time("ns: the same with res_lock and res_unlock:", begun, 10 * count);

    begun = clock_now();
    for (int i = 0; i < 100 * count; i++)
        seen = seen + (uintptr_t)own_slot();
    log_time("ns: own_slot:", begun, 100 * count);

    rounds = count;
    NEED(pthread_create(&thread, NULL, take_turns, &turn) == 0);
    begun = clock_now();
    take_turns(NULL);
    NEED(pthread_join(thread, NULL) == 0);
    log_time("ns: a turn between two threads, with a condition:", begun, 2 * count);

    begun = clock_now();
    for (int i = 0; i < count / 5; i++)
        NEED(pthread_create(&thread, NULL, give_back, NULL) == 0 && pthread_join(thread, NULL) == 0);
    log_time("ns: pthread_create and pthread_join:", begun, count / 5);
    return 0;
}

int main(int argc, char **argv)
{
    threads_init();
    if (argc < 3)
        return __LINE__;
    int number = read_number(argv[2]);

    switch (argv[1][0]) {
    case 'r': return register_kept();
    case 'a': return add_together(number);
    case 'k': return kinds();
    case 'q': return queue_of_four(number);
    case 'b': return broadcast();
    case 'l': return limits(number);
    case 'e': return endings();
    case 'x': return main_leaves();
    case 'o': return one_by_one(number);
    case 'n': return as_many_as_fit(number);
    case 'v': return own_values();
    case 's': return semaphores(number);
    case 'h': return post_in_signal();
    case 'p': return two_programs();
    case 'c': return cancelling();
    case 'w': return wait_forever();
    case 'T': return times(number);
    }
    return __LINE__;
}
