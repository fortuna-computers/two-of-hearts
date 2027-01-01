/* base2h: the one reader of this program's `signals`, which keeps what each message says for whoever waits for it.
 *
 * Without a function of b2h_signal_on, one of the threads that wait reads, and wakes the others. With one, only the
 * interruption of the main thread reads, and all wait to be woken. */
#include "signals.h"

#define _DEFAULT_SOURCE /* strnlen */
#include <stdlib.h>
#include <string.h>

#include "calls.h"
#include "log.h"
#include "own.h"
#include "signal.h"
#include "waiting.h"

#define MESSAGE_SIZE 64 /* the kernel's limit */
#define QUEUE_COUNT 64
#define SPARE_CHILDREN 16

/* All of this is changed with library_lock. */
static Stream *signals; /* NULL: not opened yet, and "stop" ends the program without any code */
static bool reading;    /* a thread waits on it */
static bool kept;       /* the program wants its signals, so they go in the queue */
static unsigned taken;  /* how many messages were read, for who wakes the others */
static void (*on_signal)(const B2hSignal *signal);

/* Only of the main thread and what interrupts it. */
static volatile bool in_function; /* stays true if it left by longjmp, until the next b2h_signal_on */
static volatile bool late;        /* something came while the function couldn't run */
static volatile unsigned runs;    /* of the function */

bool in_signal_function(void)
{
    return thread_number() == MAIN_THREAD && in_function;
}

unsigned signal_function_runs(void)
{
    return runs;
}

/* ---- The queue for b2h_signal_read and the function ---- */

static B2hSignal *queue;
static int queue_first, queue_count;

/* Without a lock. Once there, it stays, so the function never asks for it. */
static Error make_queue(void)
{
    if (__atomic_load_n(&queue, __ATOMIC_ACQUIRE))
        return OK;
    memory_lock();
    if (!queue)
        __atomic_store_n(&queue, malloc(QUEUE_COUNT * sizeof *queue), __ATOMIC_RELEASE);
    memory_unlock();
    return queue ? OK : ERROR_NO_MEMORY;
}

static void queue_add(const B2hSignal *signal)
{
    if (queue_count == QUEUE_COUNT) {
        log_line("a signal that the program didn't read is lost: more than 64 wait", NULL);
        queue_first = (queue_first + 1) % QUEUE_COUNT;
        queue_count--;
    }
    queue[(queue_first + queue_count++) % QUEUE_COUNT] = *signal;
}

static bool queue_take(B2hSignal *signal)
{
    if (queue_count == 0)
        return false;
    *signal = queue[queue_first];
    queue_first = (queue_first + 1) % QUEUE_COUNT;
    queue_count--;
    return true;
}

/* ---- The children ---- */

struct Child {
    Child *next;
    bool known; /* false: the program hasn't said that it is a child, and this is its end */
    bool news;  /* `last` wasn't given yet */
    B2hChange last;
};

static Child *children; /* those with news are in the order in which it came */
static Child *spare;
static int spare_count;

static int count_missing(void)
{
    static Child first[SPARE_CHILDREN];
    static bool begun;

    library_lock();
    for (int i = 0; !begun && i < SPARE_CHILDREN; i++)
        child_not_started(&first[i]);
    begun = true;

    int missing = SPARE_CHILDREN - spare_count;

    library_unlock();
    return missing;
}

/* For the ends that come while no memory can be asked for. */
void children_prepare(void)
{
    if (in_signal_function()) /* it may have interrupted malloc */
        return;

    int missing = count_missing();

    if (missing <= 0)
        return;
    memory_lock();
    for (; missing > 0; missing--) {
        Child *child = malloc(sizeof *child);

        if (!child)
            break;
        library_lock();
        child_not_started(child);
        library_unlock();
    }
    memory_unlock();
}

Child *child_new(void)
{
    Child *child = spare;

    if (child) {
        spare = child->next;
        spare_count--;
    }
    return child;
}

void child_not_started(Child *child)
{
    child->next = spare;
    spare = child;
    spare_count++;
}

static void add_last(Child *child)
{
    Child **end = &children;

    while (*end)
        end = &(*end)->next;
    child->next = NULL;
    *end = child;
}

void child_started(Child *child, int number)
{
    child->known = true;
    child->news = false;
    child->last = (B2hChange){ .end.number = number };
    add_last(child);
}

static Child *find_child(int number)
{
    for (Child *c = children; c; c = c->next)
        if (c->last.end.number == number)
            return c;
    return NULL;
}

static bool any_unknown(void)
{
    for (const Child *c = children; c; c = c->next)
        if (!c->known)
            return true;
    return false;
}

static Child *remove_child(int number)
{
    for (Child **at = &children; *at; at = &(*at)->next)
        if ((*at)->last.end.number == number) {
            Child *child = *at;

            *at = child->next;
            return child;
        }
    return NULL;
}

static void child_changed(const B2hChange *change)
{
    Child *child = remove_child(change->end.number);

    if (!child) {
        /* Started by other code of this program, with the kernel's call. */
        if (change->type != B2H_CHILD_ENDED)
            return;
        child = child_new();
        if (!child) {
            log_line("the end of a program that this one started is lost: no memory", NULL);
            return;
        }
        child->known = false;
    }
    child->news = true;
    child->last = *change;
    add_last(child);
}

/* ---- The messages ---- */

/* Reads a number, and moves *text after it. */
static bool take_number(const char **text, int *number)
{
    bool negative = **text == '-';
    const char *at = *text + negative;
    unsigned value = 0;

    if (*at < '0' || *at > '9')
        return false;
    for (; *at >= '0' && *at <= '9'; at++)
        value = value * 10 + (unsigned)(*at - '0');
    *number = (int)(negative ? 0u - value : value);
    *text = at;
    return true;
}

static bool take_word(const char **text, const char *word)
{
    size_t size = strlen(word);

    if (strncmp(*text, word, size) != 0)
        return false;
    *text += size;
    return true;
}

/* "ended 14 0", "paused 14" and the like. */
static bool read_change(const char *text, B2hChange *change)
{
    *change = (B2hChange){ 0 };
    if (take_word(&text, "paused "))
        change->type = B2H_CHILD_PAUSED;
    else if (take_word(&text, "continued "))
        change->type = B2H_CHILD_CONTINUED;
    else if (!take_word(&text, "ended "))
        return false;
    if (!take_number(&text, &change->end.number))
        return false;
    if (change->type != B2H_CHILD_ENDED)
        return *text == '\0';
    if (take_word(&text, " crash"))
        change->end.how = B2H_CRASHED;
    else if (take_word(&text, " stopped"))
        change->end.how = B2H_STOPPED;
    else if (!take_word(&text, " ") || !take_number(&text, &change->end.result))
        return false;
    return *text == '\0';
}

/* signal has its text and its sender. Only the kernel's word counts for a child. */
static void understand(B2hSignal *signal)
{
    static const B2hSignalType types[] = {
        [B2H_CHILD_ENDED] = B2H_SIGNAL_CHILD_ENDED,
        [B2H_CHILD_PAUSED] = B2H_SIGNAL_CHILD_PAUSED,
        [B2H_CHILD_CONTINUED] = B2H_SIGNAL_CHILD_CONTINUED,
    };
    B2hChange change;

    signal->type = B2H_SIGNAL_OTHER;
    if (strcmp(signal->text, "stop") == 0) {
        signal->type = B2H_SIGNAL_STOP;
    } else if (signal->sender == 0 && strcmp(signal->text, "continue") == 0) {
        signal->type = B2H_SIGNAL_CONTINUE;
    } else if (signal->sender == 0 && read_change(signal->text, &change)) {
        signal->type = types[change.type];
        signal->child = change.end;
        child_changed(&change);
    }
}

/* As "stop" does to a program that never opened its signals, so its parent hears `stopped`. */
static _Noreturn void end_itself(void)
{
    char path[PROC_PATH_SIZE];

    proc_path(path, process_own()->number, "");
    res2h_remove(path);
    for (;;) /* not without memory for that */
        kernel_call(CALL_EXIT, 1, 0, 0, 0, 0, 0);
}

/* One message, if there is one: ERROR_TIME_LIMIT. */
static Error read_message(void)
{
    B2hSignal signal = { 0 };
    char sender[SENDER_SIZE];
    const char *number = sender;
    size_t size;
    Error e = res2h_stream_read_from(signals, signal.text, MESSAGE_SIZE, &size, sender, sizeof sender, 0);

    if (e != OK)
        return e;
    taken++;
    take_number(&number, &signal.sender);
    understand(&signal);
    if (kept)
        queue_add(&signal);
    else if (signal.type == B2H_SIGNAL_STOP)
        end_itself();
    return OK;
}

static Error read_all(void)
{
    unsigned before = taken;
    Error e;

    do
        e = read_message();
    while (e == OK);
    if (taken != before)
        waiters_wake(&signals);
    return e == ERROR_TIME_LIMIT ? OK : e;
}

static Error open_signals(void)
{
    char path[PROC_PATH_SIZE];

    if (signals)
        return OK;
    proc_path(path, process_own()->number, "/signals");
    return res2h_stream_open(path, OPEN_READ, &signals, 0);
}

/* ---- Waiting ---- */

/* Whether another thread is about to read something. */
static bool is_being_read(void)
{
    Wait wait = { HANDLE(signals), WAIT_READ, false };

    return reading && res2h_wait(&wait, 1, 0) == OK;
}

/* Waits for more messages, as the reader or to be woken by it. Gives the lock back meanwhile. */
static Error wait_more(bool in_main, uint32_t limit_ms)
{
    bool reads = !on_signal && !reading;
    Waiter *waiter = NULL;
    Error e;

    /* The main thread that reads needs no stream to be woken, unless another thread may still add a child whose end it
     * has read. Another thread that reads does: b2h_signal_on may take the reading away from it. */
    if (!reads || !in_main || any_unknown()) {
        waiter = waiter_begin(&signals);
        if (!waiter) {
            library_unlock();
            e = waiter_create();
            library_lock();
            return e; /* who called looks again */
        }
    }
    if (reads)
        reading = true;
    library_unlock();
    if (waiter) {
        e = waiter_sleep(waiter, reads ? signals : NULL, limit_ms);
    } else {
        Wait wait = { HANDLE(signals), WAIT_READ, false };

        e = res2h_wait(&wait, 1, limit_ms);
    }
    library_lock();
    if (waiter)
        waiter_end(waiter);
    if (reads)
        reading = false;
    return e == ERROR_TIME_LIMIT || e == ERROR_INTERRUPTED ? OK : e;
}

/* Called with library_lock. ERROR_TIME_LIMIT: what it looks for isn't there yet. */
typedef Error Look(void *wanted);

static Error wait_for(Look *look, void *wanted, uint32_t limit_ms)
{
    const bool in_main = thread_number() == MAIN_THREAD;
    const unsigned before = runs;
    Limit limit;
    /* Nothing can come while the function runs. */
    Error e = limit_start(&limit, in_signal_function() ? 0 : limit_ms);

    if (e != OK)
        return e;
    children_prepare();
    library_lock();
    e = open_signals();
    while (e == OK) {
        while (!on_signal && is_being_read()) {
            library_unlock();
            sleep_ms(1);
            library_lock();
        }
        if (!on_signal && !reading)
            e = read_all();
        if (e == OK)
            e = look(wanted);
        if (e != ERROR_TIME_LIMIT)
            break;
        if (in_main && limit_ms != 0 && runs != before) {
            e = ERROR_INTERRUPTED;
            break;
        }

        uint32_t left = limit_left(&limit);

        if (left == 0)
            break;
        e = wait_more(in_main, left);
    }
    if (!reading && !on_signal) /* another one must read from now on */
        waiters_wake(&signals);
    library_unlock();
    return e;
}

typedef struct {
    int number;   /* 0: any */
    bool changes; /* not only the end */
    B2hChange found;
} WantedChild;

static Error look_child(void *data)
{
    WantedChild *wanted = data;
    Error e = ERROR_NOT_FOUND;

    for (Child *c = children; c; c = c->next) {
        /* One that isn't known is left for the thread that started it, which is about to say so. */
        if (wanted->number == 0 ? !c->known : wanted->number != c->last.end.number)
            continue;
        e = ERROR_TIME_LIMIT;
        if (!c->news || (c->last.type != B2H_CHILD_ENDED && !wanted->changes))
            continue;
        wanted->found = c->last;
        c->news = false;
        if (c->last.type == B2H_CHILD_ENDED)
            child_not_started(remove_child(c->last.end.number));
        return OK;
    }
    return e;
}

Error b2h_process_wait(int number, B2hEnd *end, uint32_t limit_ms)
{
    WantedChild wanted = { .number = number };
    Error e = wait_for(look_child, &wanted, limit_ms);

    if (e == OK && end)
        *end = wanted.found.end;
    return e;
}

Error b2h_process_wait_change(int number, B2hChange *change, uint32_t limit_ms)
{
    WantedChild wanted = { .number = number, .changes = true };
    Error e = wait_for(look_child, &wanted, limit_ms);

    if (e == OK && change)
        *change = wanted.found;
    return e;
}

Error b2h_process_add_child(int number)
{
    Error e = OK;

    if (number < 1)
        return ERROR_BAD_REQUEST;
    children_prepare();
    library_lock();

    Child *child = find_child(number);

    if (child && child->known) {
        e = ERROR_BAD_REQUEST;
    } else if (child) {
        child->known = true;
        waiters_wake(&signals); /* who waits for any child can have its end now */
    } else if ((child = child_new())) {
        child_started(child, number);
    } else {
        e = ERROR_NO_MEMORY;
    }
    library_unlock();
    return e;
}

/* ---- Reading them ---- */

/* From now on they are for the program. */
static Error begin_reading(void)
{
    Error e = make_queue();

    if (e != OK)
        return e;
    library_lock();
    e = on_signal ? ERROR_BAD_REQUEST : open_signals();
    if (e == OK)
        kept = true;
    library_unlock();
    return e;
}

static Error look_signal(void *signal)
{
    if (on_signal) /* given meanwhile */
        return ERROR_BAD_REQUEST;
    return queue_take(signal) ? OK : ERROR_TIME_LIMIT;
}

Error b2h_signal_read(B2hSignal *signal, uint32_t limit_ms)
{
    Error e = begin_reading();

    return e == OK ? wait_for(look_signal, signal, limit_ms) : e;
}

Error b2h_signal_handle(Handle **handle)
{
    Error e = begin_reading();

    *handle = e == OK ? HANDLE(signals) : NULL;
    return e;
}

/* ---- The function ---- */

/* The next signal and who gets it, or NULL. */
static void (*next_for_function(B2hSignal *signal))(const B2hSignal *)
{
    void (*function)(const B2hSignal *) = NULL;
    unsigned before = taken;

    library_lock();
    if (on_signal) {
        while (queue_count == 0 && read_message() == OK)
            ;
        if (queue_take(signal))
            function = on_signal;
        if (taken != before)
            waiters_wake(&signals);
    }
    library_unlock();
    return function;
}

static void deliver(void)
{
    do {
        void (*function)(const B2hSignal *);
        B2hSignal signal;

        in_function = true;
        late = false;
        while ((function = next_for_function(&signal))) {
            in_function = true; /* also after a b2h_signal_on inside it */
            runs++;
            function(&signal);
        }
        in_function = false;
    } while (late); /* it came right before in_function was false */
}

/* The kernel runs it in the main thread, wherever that is, and never inside itself. */
static void interrupted(void)
{
    if (in_function || main_has_lock())
        late = true;
    else
        deliver();
}

void signals_deliver_late(void)
{
    if (late && !in_function)
        deliver();
}

static Error give_function(void (*function)(const B2hSignal *signal))
{
    const bool kept_before = kept;
    Error e = open_signals();

    if (e != OK)
        return e;
    kept = true;
    e = process_on_signal(interrupted);
    if (e != OK) {
        kept = kept_before;
        return e;
    }
    on_signal = function;
    late = true; /* what waits in the queue */
    return OK;
}

Error b2h_signal_on(void (*function)(const B2hSignal *signal))
{
    if (thread_number() != MAIN_THREAD)
        return ERROR_BAD_REQUEST;

    Error e = OK;

    if (function) {
        e = make_queue();
        if (e != OK)
            return e;
        children_prepare();
    }
    library_lock();
    if (function) {
        e = give_function(function);
    } else if (on_signal) {
        e = process_on_signal(NULL);
        on_signal = NULL;
    }
    if (e == OK)
        in_function = false;
    waiters_wake(&signals); /* who reads has changed */
    library_unlock();
    return e;
}

/* ---- Sending ---- */

Error b2h_signal_send(int number, const char *text)
{
    char path[PROC_PATH_SIZE];
    size_t size = strnlen(text, MESSAGE_SIZE + 1);
    Stream *stream;

    if (number < 1 || size < 1 || size > MESSAGE_SIZE)
        return ERROR_BAD_REQUEST;
    proc_path(path, number, "/signals");

    Error e = res2h_stream_open(path, OPEN_WRITE, &stream, 0);

    if (e != OK)
        return e;
    e = res2h_stream_write(stream, text, size, NULL, 0);
    res2h_stream_close(stream);
    return e;
}
