/* base2h, the function of b2h_signal_on, by a program that uses the library: test/kernel/library-on-signal.c starts it.
 * The first argument is a letter that says which, the second how many times. Returns 0, or the line of the first thing
 * that wasn't as it should, which it also logs. */
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#include "library-children.h"

#define BURST 100 /* more than the queue of b2h_signal_read holds */

static char own[12]; /* this program's number */

/* What the function saw. */
static volatile int count, stops, numbers, ends, last_ended, running;
static volatile int wrong; /* the line of what it found wrong */

static jmp_buf place;

/* ---- The functions ---- */

static void note(const B2hSignal *signal)
{
    if (running)
        wrong = __LINE__; /* never inside itself */
    running = 1;
    if (signal->type == B2H_SIGNAL_STOP)
        stops = stops + 1;
    if (signal->type == B2H_SIGNAL_CHILD_ENDED) {
        ends = ends + 1;
        last_ended = signal->child.number;
    }
    if (signal->type == B2H_SIGNAL_OTHER && atoi(signal->text) > 0) {
        if (atoi(signal->text) != numbers + 1)
            wrong = __LINE__;
        numbers = numbers + 1;
    }
    count = count + 1;
    running = 0;
}

static void leave(const B2hSignal *signal)
{
    note(signal);
    if (signal->type == B2H_SIGNAL_STOP)
        longjmp(place, 1);
}

static void only_once(const B2hSignal *signal)
{
    note(signal);
    if (b2h_signal_on(NULL) != OK)
        wrong = __LINE__;
}

static volatile int inside, started_inside, added_inside;

/* No limit counts here, or it would never return. */
static void wait_inside(const B2hSignal *signal)
{
    const char *args[] = { "library-child", "r", "6", NULL };
    B2hSignal other;
    int number;

    note(signal);
    if (signal->type != B2H_SIGNAL_STOP)
        return;
    if (b2h_process_wait(inside, NULL, FOREVER) != ERROR_TIME_LIMIT ||
        b2h_process_wait(inside, NULL, 60000) != ERROR_TIME_LIMIT ||
        b2h_process_wait(NOBODY, NULL, FOREVER) != ERROR_NOT_FOUND ||
        b2h_signal_read(&other, FOREVER) != ERROR_BAD_REQUEST)
        wrong = __LINE__;
    if (b2h_process_start(CHILD, args, NULL, NULL, NULL, &number) != OK)
        wrong = __LINE__;
    started_inside = number;
    if (start_untold("r", "4", &number) != OK || b2h_process_add_child(number) != OK ||
        b2h_process_add_child(number) != ERROR_BAD_REQUEST)
        wrong = __LINE__;
    added_inside = number;
}

/* ---- Help ---- */

/* Without calls, until the function has changed it. */
static void calculate_until(const volatile int *number, int least)
{
    static volatile unsigned sum;

    while (*number < least)
        sum = sum * 33 + 7;
}

static Error send_soon(const char *text, int *number)
{
    return start_with("l", own, text, NULL, NULL, number);
}

/* Its end, also if the function runs for other things meanwhile. */
static bool ended_at_last(int number, B2hEndHow how, int result)
{
    B2hEnd end;
    Error e;

    while ((e = b2h_process_wait(number, &end, SOON)) == ERROR_INTERRUPTED)
        ;
    return e == OK && end.number == number && end.how == how && end.result == result;
}

/* ---- Calculating ---- */

static int stop_calculation(void)
{
    int a;

    NEED(b2h_signal_on(NULL) == OK && b2h_signal_on(note) == OK);
    NEED(send_soon("stop", &a) == OK);
    calculate_until(&stops, 1);
    calculate_until(&ends, 1);
    NEED(stops == 1 && last_ended == a && count == 2);
    NEED(b2h_process_wait(a, NULL, 0) == OK); /* an end goes to both */
    return wrong;
}

typedef struct {
    int total;
    int ahead; /* how many may wait for the function at once */
} Numbers;

static Error send_error;

/* "1", "2" and so on, by a thread. Not by a child: when the signals are full the kernel loses the end of one. */
static void send_numbers(void *data)
{
    const Numbers *n = data;

    for (int i = 1; i <= n->total && send_error == OK; i++) {
        char text[12];
        Error e;

        write_number(text, i);
        while (i - numbers > n->ahead)
            sleep_ms(1);
        while ((e = b2h_signal_send(process_own()->number, text)) == ERROR_TIME_LIMIT)
            sleep_ms(1); /* it has too many */
        send_error = e;
    }
}

static int take_burst(void)
{
    static Numbers all = { BURST, BURST };
    int sleeper;

    NEED(b2h_signal_on(note) == OK && start("w", NULL, &sleeper) == OK);
    NEED(thread_start("sends", send_numbers, &all, 16384, NULL) == OK);
    calculate_until(&numbers, BURST);

    /* They find a lock of the library taken, which the main thread has most of the time. */
    numbers = 0;
    NEED(thread_start("sends", send_numbers, &all, 16384, NULL) == OK);
    while (numbers < BURST)
        NEED(b2h_process_wait(sleeper, NULL, 0) == ERROR_TIME_LIMIT);
    NEED(count == 2 * BURST && send_error == OK);
    NEED(b2h_process_end(sleeper) == OK && ended_at_last(sleeper, B2H_STOPPED, 0));
    return wrong;
}

/* ---- Waiting ---- */

static int interrupt_waits(void)
{
    B2hSignal signal;
    Handle *handle;
    int sleeper, a;

    NEED(b2h_signal_on(note) == OK && start("w", NULL, &sleeper) == OK);
    NEED(b2h_signal_read(&signal, 0) == ERROR_BAD_REQUEST && b2h_signal_handle(&handle) == ERROR_BAD_REQUEST);
    for (int i = 0; i < 2; i++) {
        uint32_t limit_ms = i == 0 ? FOREVER : SOON;

        NEED(send_soon("stop", &a) == OK);
        NEED(b2h_process_wait(sleeper, NULL, limit_ms) == ERROR_INTERRUPTED && stops == i + 1);
        NEED(ended_at_last(a, B2H_FINISHED, 0));
        calculate_until(&ends, i + 1);

        /* The end of another child interrupts too, and isn't lost. */
        NEED(start("r", "3", &a) == OK);
        while (ends == i + 1)
            NEED(b2h_process_wait(sleeper, NULL, limit_ms) == ERROR_INTERRUPTED || ends > i + 1);
        NEED(last_ended == a && ended(a, B2H_FINISHED, 3));
        ends = i + 1;
    }
    NEED(b2h_process_wait(sleeper, NULL, 20) == ERROR_TIME_LIMIT);

    /* What it waits for, also when the function ran for that. */
    int before = count;

    NEED(b2h_process_end(sleeper) == OK && ended(sleeper, B2H_STOPPED, 0) && count == before + 1);
    return wrong;
}

static int wait_in_function(void)
{
    int sleeper, sender;

    NEED(start("w", NULL, &sleeper) == OK);
    inside = sleeper;
    NEED(b2h_signal_on(wait_inside) == OK && send_soon("stop", &sender) == OK);
    calculate_until(&stops, 1);
    NEED(wrong == 0 && ended_at_last(sender, B2H_FINISHED, 0) && ended_at_last(started_inside, B2H_FINISHED, 6));
    NEED(ended_at_last(added_inside, B2H_FINISHED, 4));
    NEED(b2h_process_end(sleeper) == OK && ended_at_last(sleeper, B2H_STOPPED, 0));
    return wrong;
}

/* ---- Leaving it ---- */

static volatile int asked; /* how many times further_stops must have sent "stop" */

/* By a thread, since a function that leaves b2h_signal_send would leave its stream open. */
static void further_stops(void *data)
{
    const int times = *(const int *)data;

    for (int sent = 0; sent < times; sent++) {
        while (asked == sent)
            sleep_ms(1);
        if (sent % 4 > 1) /* the main thread is already waiting or calculating */
            sleep_ms(2);
        b2h_signal_send(process_own()->number, "stop");
    }
}

static int leave_function(int times)
{
    static int sleeper, all;
    int a;

    all = times;
    NEED(start("w", NULL, &sleeper) == OK && thread_start("stops", further_stops, &all, 16384, NULL) == OK);
    setjmp(place);
    if (stops < all) {
        NEED(stops == asked && b2h_signal_on(leave) == OK);
        asked = stops + 1;
        if (stops % 2)
            calculate_until(&stops, all + 1);
        else
            b2h_process_wait(sleeper, NULL, FOREVER);
        NEED(false);
    }

    /* Without the function, waits are as before. It left by longjmp, and wasn't given again. */
    NEED(b2h_signal_on(NULL) == OK && send_soon("hello", &a) == OK && ended(a, B2H_FINISHED, 0));
    NEED(b2h_process_wait(sleeper, NULL, 10) == ERROR_TIME_LIMIT);

    /* In the middle of a wait that sleeps. */
    stops = 0;
    if (setjmp(place) == 0) {
        NEED(b2h_signal_on(leave) == OK && send_soon("stop", &a) == OK);
        b2h_process_wait(sleeper, NULL, FOREVER);
        NEED(false);
    }
    NEED(stops == 1 && b2h_signal_on(note) == OK);
    NEED(b2h_process_end(sleeper) == OK && ended_at_last(sleeper, B2H_STOPPED, 0));
    return wrong;
}

/* ---- Taking it away ---- */

static int remove_function(void)
{
    const int self = process_own()->number;
    B2hSignal signal;
    int sleeper, a;

    /* What waits to be read goes to the function first. */
    NEED(b2h_signal_read(&signal, 0) == ERROR_TIME_LIMIT && start("w", NULL, &sleeper) == OK);
    NEED(b2h_signal_send(self, "1") == OK && b2h_signal_send(self, "2") == OK);
    NEED(b2h_process_wait(sleeper, NULL, 0) == ERROR_TIME_LIMIT); /* now they are in the queue */
    NEED(b2h_signal_send(self, "3") == OK && numbers == 0);
    NEED(b2h_signal_on(note) == OK && numbers == 3);

    NEED(b2h_signal_on(NULL) == OK && b2h_process_stop(self) == OK);
    NEED(b2h_process_wait(sleeper, NULL, 20) == ERROR_TIME_LIMIT && stops == 0);
    NEED(b2h_signal_read(&signal, 0) == OK && signal.type == B2H_SIGNAL_STOP);

    /* It takes itself away, and the second one waits to be read. The wait ends, since it ran. */
    count = 0;
    NEED(b2h_signal_on(only_once) == OK && send_soon("hello", &a) == OK);
    NEED(b2h_process_wait(sleeper, NULL, SOON) == ERROR_INTERRUPTED && count == 1);
    NEED(ended(a, B2H_FINISHED, 0) && count == 1);
    NEED(b2h_signal_read(&signal, 0) == OK && signal.child.number == a);
    NEED(b2h_process_end(sleeper) == OK && ended(sleeper, B2H_STOPPED, 0));
    return wrong;
}

/* ---- Other threads ---- */

static volatile int further_step;
static Error further_error;
static int further_child;

/* data NULL: for the child; otherwise for a signal. */
static void wait_further(void *data)
{
    B2hSignal signal;

    if (data) {
        further_error = b2h_signal_read(&signal, SOON);
    } else {
        further_error = b2h_signal_on(note) != ERROR_BAD_REQUEST || b2h_signal_on(NULL) != ERROR_BAD_REQUEST
                            ? ERROR_WRONG_TYPE
                            : b2h_process_wait(further_child, NULL, SOON);
    }
    __atomic_store_n(&further_step, 1, __ATOMIC_SEQ_CST);
}

static bool further_done(void)
{
    for (int i = 0; i < SOON && !__atomic_load_n(&further_step, __ATOMIC_SEQ_CST); i++)
        sleep_ms(1);
    return __atomic_exchange_n(&further_step, 0, __ATOMIC_SEQ_CST) == 1;
}

/* Another thread is the one that reads when the function is given, and then when it is taken away. */
static int give_while_read(void)
{
    for (int i = 0; i < 2; i++) {
        NEED(start("w", NULL, &further_child) == OK && thread_start("waits", wait_further, NULL, 16384, NULL) == OK);
        sleep_ms(20);
        NEED(b2h_signal_on(note) == OK);
        if (i == 1) {
            sleep_ms(20);
            NEED(b2h_signal_on(NULL) == OK);
        }
        NEED(b2h_process_end(further_child) == OK && further_done() && further_error == OK);
        NEED(ends == 1 && b2h_signal_on(NULL) == OK);
    }

    B2hSignal signal;

    NEED(b2h_signal_read(&signal, 0) == OK && signal.type == B2H_SIGNAL_CHILD_ENDED);
    NEED(thread_start("reads", wait_further, own, 16384, NULL) == OK);
    sleep_ms(20);
    NEED(b2h_signal_on(note) == OK && further_done() && further_error == ERROR_BAD_REQUEST);
    return wrong;
}

/* ---- Waiting for a thread ---- */

static Block *door; /* a thread that waits for it ends when the main one opens it */

static void pass_door(void *data)
{
    (void)data;
    if (res2h_lock(HANDLE(door), FOREVER, NULL) == OK)
        res2h_unlock(HANDLE(door));
}

static void do_nothing(void *data)
{
    (void)data;
}

static int waiting_thread, ended_thread;

static void wait_thread_inside(const B2hSignal *signal)
{
    note(signal);
    if (signal->type == B2H_SIGNAL_STOP &&
        (b2h_thread_wait(waiting_thread, FOREVER) != ERROR_TIME_LIMIT || b2h_thread_wait(ended_thread, FOREVER) != OK ||
         b2h_thread_wait(ended_thread, FOREVER) != ERROR_NOT_FOUND))
        wrong = __LINE__;
}

static int wait_for_threads(int times)
{
    static Numbers all;
    int sender, number;

    NEED(b2h_lock_create(&door) == OK && res2h_lock(HANDLE(door), FOREVER, NULL) == OK);
    NEED(b2h_thread_start(pass_door, NULL, &waiting_thread) == OK);
    NEED(b2h_thread_start(do_nothing, NULL, &ended_thread) == OK);
    sleep_ms(50);

    /* Inside the function it only looks, and the wait outside is interrupted. */
    NEED(b2h_signal_on(wait_thread_inside) == OK && send_soon("stop", &sender) == OK);
    NEED(b2h_thread_wait(waiting_thread, FOREVER) == ERROR_INTERRUPTED && stops == 1 && wrong == 0);
    NEED(ended_at_last(sender, B2H_FINISHED, 0));
    calculate_until(&ends, 1);
    NEED(b2h_thread_wait(waiting_thread, 0) == ERROR_TIME_LIMIT);
    NEED(b2h_thread_wait(waiting_thread, 20) == ERROR_TIME_LIMIT);

    /* Left by longjmp in the middle, and the same one again. */
    if (setjmp(place) == 0) {
        NEED(b2h_signal_on(leave) == OK && send_soon("stop", &sender) == OK);
        b2h_thread_wait(waiting_thread, FOREVER);
        NEED(false);
    }
    NEED(stops == 2 && b2h_signal_on(note) == OK && res2h_unlock(HANDLE(door)) == OK);
    NEED(ended_at_last(sender, B2H_FINISHED, 0));
    while (ends < 2)
        sleep_ms(1);
    NEED(b2h_thread_wait(waiting_thread, SOON) == OK);

    /* At any moment of starting and waiting. */
    all = (Numbers){ times * 10, 10 };
    NEED(thread_start("sends", send_numbers, &all, 16384, NULL) == OK);
    while (numbers < all.total && send_error == OK) {
        Error e;

        NEED(b2h_thread_start(do_nothing, NULL, &number) == OK);
        while ((e = b2h_thread_wait(number, SOON)) == ERROR_INTERRUPTED)
            ;
        NEED(e == OK);
    }
    NEED(send_error == OK);
    return wrong;
}

static volatile int finish;

/* Takes the library's locks, and asks for memory, all the time. */
static void disturb(void *data)
{
    Stream *reader, *writer;

    (void)data;
    further_error = OK;
    while (!finish && further_error == OK) {
        free(malloc(5000));
        further_error = b2h_pipe_create(&reader, &writer);
        if (further_error != OK)
            break;
        res2h_stream_close(reader);
        res2h_stream_close(writer);
        if (b2h_process_wait(NOBODY, NULL, 0) != ERROR_NOT_FOUND)
            further_error = ERROR_BAD_REQUEST;
    }
    __atomic_store_n(&further_step, 1, __ATOMIC_SEQ_CST);
}

/* The function runs at any moment: while the main thread is in malloc or has a lock, and while the other one has. */
static int meet_the_locks(int times)
{
    static Numbers all;
    int a;

    all = (Numbers){ times * 40, 10 };
    NEED(b2h_signal_on(note) == OK && thread_start("disturbs", disturb, NULL, 16384, NULL) == OK);
    NEED(thread_start("sends", send_numbers, &all, 16384, NULL) == OK);
    for (int i = 0; i < times; i++) {
        Stream *reader, *writer;

        NEED(start("r", "5", &a) == OK);
        for (int j = 0; j < 20; j++)
            free(malloc(3000));
        NEED(b2h_pipe_create(&reader, &writer) == OK);
        NEED(res2h_stream_close(reader) == OK && res2h_stream_close(writer) == OK);
        NEED(ended_at_last(a, B2H_FINISHED, 5) && further_error == OK);
    }
    while (numbers < all.total && send_error == OK) /* most of them come inside malloc */
        free(malloc(3000));
    finish = 1;
    NEED(further_done() && further_error == OK && send_error == OK && ends == times);
    return wrong;
}

/* ---- */

/* A board without memory protection. "stop" still ends the program in its next wait. */
static int not_supported(void)
{
    NEED(b2h_signal_on(note) == ERROR_NOT_SUPPORTED && b2h_signal_on(NULL) == OK);
    return 0;
}

static int run(char letter, int times)
{
    switch (letter) {
    case 'c': return stop_calculation();
    case 'b': return take_burst();
    case 'w': return interrupt_waits();
    case 'i': return wait_in_function();
    case 'l': return leave_function(times);
    case 'r': return remove_function();
    case 'f': return give_while_read();
    case 'm': return meet_the_locks(times);
    case 't': return wait_for_threads(times);
    case 'n': return not_supported();
    }
    return -1;
}

int main(int argument_count, char **args)
{
    if (argument_count < 3)
        return -1;
    LOG(""); /* before there are other threads */
    write_number(own, process_own()->number);
    return run(args[1][0], atoi(args[2]));
}
