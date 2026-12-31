/* The drivers: starting, stopping and restarting them. Their devices are in device.c. */
#include "driver.h"

#include <inttypes.h>
#include <string.h>

#include "driver_internal.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "platform_limits.h"

#define SLOW_CALL_MS 10000
/* If a driver asks for a restart again this soon, the last one didn't help: the next step. */
#define ASKED_AGAIN_US (60 * 1000000ull)

/* All starts, stops and restarts happen in this thread, one at a time. It never ends, so that
 * waking it is always safe. */
static _Atomic(Thread *) drivers_thread;

static Driver *const no_drivers[] = { NULL };
static Driver *const *drivers = no_drivers; /* in the order they start; changes once, under
                                             * the lock */
static atomic_bool stopping;                /* drivers_stop was called */

/* What other threads ask of the thread "drivers". It is on the stack of the one that waits. */
typedef struct Request Request;
struct Request {
    enum { REQUEST_START, REQUEST_STOP, REQUEST_RETRY, REQUEST_WAIT, REQUEST_RESTART,
           REQUEST_GIVE } what;
    Recovery recovery; /* for retry, wait and restart */
    const char *type;     /* for give */
    DeviceEvents *events; /* for give */
    bool works;        /* the answer: that driver is working */
    bool done;
    Thread *thread;
    Request *next;
};
static Request *requests; /* the oldest first */

/* ---- One driver. From here to the requests, all runs in the thread "drivers". Only it changes
 * a driver's status, running, open and starts, so it reads them without the lock. ---- */

static bool works(const Driver *d)
{
    return d->part.status.phase == PART_WORKING;
}

/* True if d is base or needs it to work. NULL is below all. */
static bool depends_on(const Driver *d, const Driver *base)
{
    while (d && d != base)
        d = d->uses;
    return d == base;
}

static void wait_for_calls(Driver *d)
{
    bool logged = false;

    lock(&parts_lock);
    while (d->state.calls > 0) {
        unlock(&parts_lock);
        if (!thread_sleep(SLOW_CALL_MS) && !logged) {
            log_error("drivers", "%s: still waiting for a call to end", d->part.name);
            logged = true;
        }
        lock(&parts_lock);
    }
    unlock(&parts_lock);
}

/* From now on, no new calls. With parts_lock held. */
static void close_driver(Driver *d)
{
    d->state.open = false;
    for (Device *device = d->state.devices; device; device = device->next)
        device->gone = true;
}

/* Leaves the phase alone if it fails: fail_unfinished() decides that. */
static void start_driver(Driver *d)
{
    PartStatus *status = &d->part.status;
    Driver *below = d->uses;

    if (below && !works(below)) {
        lock(&parts_lock);
        status->error = below->part.status.error;
        status->cause = below->part.status.cause ? below->part.status.cause : &below->part;
        unlock(&parts_lock);
        return;
    }

    lock(&parts_lock);
    d->state.running = d->state.open = true;
    if (d->state.starts++ > 0)
        d->part.counts.restarts++;
    status->error = OK;
    status->cause = NULL;
    unlock(&parts_lock);
    atomic_store(&d->state.asked, false); /* this start is what it asked for */

    uint64_t start_us = time_now_us();
    Error e = d->start();
    if (e == OK) {
        log_info("drivers", "%s: started (%" PRIu64 " ms)", d->part.name,
                 (time_now_us() - start_us) / 1000);
        lock(&parts_lock);
        status->phase = PART_WORKING;
        unlock(&parts_lock);
        return;
    }

    /* It should have removed its devices, but a module must never keep one of a failed driver. */
    lock(&parts_lock);
    status->error = e;
    part_count_error_locked(&d->part, e);
    close_driver(d);
    unlock(&parts_lock);
    wait_for_calls(d);
    devices_remove_all(d, false);
    lock(&parts_lock);
    d->state.running = false;
    unlock(&parts_lock);
}

/* ---- Several drivers ---- */

/* Marks as failed those that a start or restart left without working. */
static void fail_unfinished(void)
{
    for (int i = 0; drivers[i]; i++) {
        PartStatus *status = &drivers[i]->part.status;
        const char *name = drivers[i]->part.name;

        if (status->phase != PART_STARTING && status->phase != PART_RESTARTING)
            continue;
        lock(&parts_lock);
        status->phase = PART_FAILED;
        unlock(&parts_lock);
        if (status->cause)
            log_error("drivers", "%s: failed: %s failed", name, status->cause->name);
        else
            log_error("drivers", "%s: failed: %s", name, error_text(status->error));
    }
}

/* Stops base and all that depend on it (NULL: every driver), and gives them the new phase. */
static void stop_group(Driver *base, PartPhase phase)
{
    int count = 0;

    lock(&parts_lock);
    for (; drivers[count]; count++)
        if (depends_on(drivers[count], base)) {
            drivers[count]->part.status.phase = phase;
            close_driver(drivers[count]);
        }
    unlock(&parts_lock);

    /* All of them before the first stop: a call to one may be using another. */
    for (int i = 0; i < count; i++)
        if (depends_on(drivers[i], base))
            wait_for_calls(drivers[i]);

    for (int i = count - 1; i >= 0; i--) {
        Driver *d = drivers[i];

        if (!depends_on(d, base) || !d->state.running)
            continue;
        d->stop();
        devices_remove_all(d, phase == PART_RESTARTING);
        lock(&parts_lock);
        d->state.running = false;
        unlock(&parts_lock);
    }
}

static void restart_group(Driver *base)
{
    stop_group(base, PART_RESTARTING);
    for (int i = 0; drivers[i] && !atomic_load(&stopping); i++)
        if (depends_on(drivers[i], base))
            start_driver(drivers[i]);
}

/* For a driver that works but is of no use. */
static void give_up(Driver *d)
{
    log_error("drivers", "%s: failed: %s", d->part.name, error_text(ERROR_NO_ANSWER));
    for (int i = 0; drivers[i]; i++) {
        Driver *above = drivers[i];

        if (above == d || !depends_on(above, d) || !works(above))
            continue;
        log_error("drivers", "%s: failed: %s failed", above->part.name, d->part.name);
        lock(&parts_lock);
        above->part.status.error = ERROR_NO_ANSWER;
        above->part.status.cause = &d->part;
        unlock(&parts_lock);
    }
    lock(&parts_lock);
    d->part.status.error = ERROR_NO_ANSWER;
    d->part.status.cause = NULL;
    unlock(&parts_lock);
    stop_group(d, PART_FAILED);
}

/* Restarts d (step 0) or one below it (1, 2...), going further down while d doesn't start.
 * Returns the next step. */
static int recover(Driver *d, int step)
{
    Driver *base = d;

    for (int i = 0; i < step && base; i++)
        base = base->uses;
    if (!base) {
        give_up(d);
        return step;
    }
    do {
        if (base != d)
            log_error("drivers", "%s: still not working, restarting %s", d->part.name,
                      base->part.name);
        restart_group(base);
        base = base->uses;
        step++;
    } while (base && !works(d) && !atomic_load(&stopping));

    if (!atomic_load(&stopping))
        fail_unfinished();
    return step;
}

/* ---- The requests ---- */

static void start_all(void)
{
    for (int i = 0; drivers[i] && !atomic_load(&stopping); i++) {
        lock(&parts_lock);
        drivers[i]->part.status.phase = PART_STARTING;
        unlock(&parts_lock);
        start_driver(drivers[i]);
        fail_unfinished();
    }
}

static void retry(Recovery *r)
{
    Driver *d = r->driver;

    if (!works(d))
        return;
    if (d->state.starts != r->seen) { /* another thread met the same fault first */
        r->step++;
        return;
    }
    if (r->step == 0) { /* later steps are for the same fault */
        part_count_error(&d->part, ERROR_NO_ANSWER);
        log_error("drivers", "%s: not answering, restarting", d->part.name);
    }
    r->step = recover(d, r->step);
}

static void restart_by_hand(Driver *d)
{
    Driver *base = d;

    for (Driver *below = d; below; below = below->uses)
        if (below->part.status.phase == PART_FAILED)
            base = below;
    log_info("drivers", "%s: restarting by hand", base->part.name);
    base->state.asked_step = 0;
    d->state.asked_step = 0;
    restart_group(base);
    if (!atomic_load(&stopping))
        fail_unfinished();
}

static void give(const char *type, DeviceEvents *events)
{
    lock(&parts_lock); /* device_add looks at it with the lock */
    type_set_events(type, events);
    unlock(&parts_lock);
    for (int i = 0; drivers[i]; i++)
        if (drivers[i]->type && strcmp(drivers[i]->type, type) == 0)
            devices_give(drivers[i], events);
}

/* These are done even after drivers_stop was called. */
static bool always_done(const Request *r)
{
    return r->what == REQUEST_STOP || r->what == REQUEST_GIVE;
}

static void handle(Request *r)
{
    if (r->what == REQUEST_STOP) {
        stop_group(NULL, PART_STOPPED);
        return;
    }
    if (r->what == REQUEST_GIVE) {
        give(r->type, r->events);
        return;
    }
    if (atomic_load(&stopping))
        return;
    switch (r->what) {
    case REQUEST_START:
        start_all();
        break;
    case REQUEST_RETRY:
        retry(&r->recovery);
        break;
    case REQUEST_RESTART:
        restart_by_hand(r->recovery.driver);
        break;
    case REQUEST_WAIT: /* the restart it waits for ended before this request's turn */
    case REQUEST_STOP:
    case REQUEST_GIVE:
        break;
    }
}

static void handle_asked(Driver *d)
{
    if (!works(d)) /* it is about its previous life */
        return;
    part_count_error(&d->part, ERROR_NO_ANSWER);
    if (d->state.asked_step > 0 && time_now_us() - d->state.asked_us < ASKED_AGAIN_US) {
        log_error("drivers", "%s: stopped by itself again too soon", d->part.name);
    } else {
        log_error("drivers", "%s: stopped by itself, restarting", d->part.name);
        d->state.asked_step = 0;
    }
    d->state.asked_step = recover(d, d->state.asked_step);
    d->state.asked_us = time_now_us();
}

static Request *next_request(void)
{
    lock(&parts_lock);
    Request *r = requests;
    if (r)
        requests = r->next;
    unlock(&parts_lock);
    return r;
}

static void answer(Request *r)
{
    Driver *d = r->recovery.driver;

    /* With the lock held until the end: once done is seen, the request and its thread may
     * no longer exist. */
    lock(&parts_lock);
    if (d) {
        r->works = works(d) && !atomic_load(&stopping);
        r->recovery.seen = d->state.starts;
    }
    r->done = true;
    thread_wake(r->thread);
    unlock(&parts_lock);
}

static Driver *next_asked(void)
{
    if (!atomic_load(&stopping))
        for (int i = 0; drivers[i]; i++)
            if (atomic_exchange(&drivers[i]->state.asked, false))
                return drivers[i];
    return NULL;
}

static void run_drivers(void *arg)
{
    (void)arg;
    for (;;) {
        Request *r = next_request();
        Driver *d;

        if (r) {
            handle(r);
            answer(r);
        } else if ((d = next_asked())) {
            handle_asked(d);
        } else {
            thread_sleep(FOREVER);
        }
    }
}

/* ---- What other threads call ---- */

/* Waits until the thread "drivers" has handled it. */
static void ask(Request *r)
{
    lock(&parts_lock);
    Thread *thread = atomic_load(&drivers_thread);
    if (!thread || (atomic_load(&stopping) && !always_done(r))) {
        unlock(&parts_lock);
        return;
    }
    r->thread = thread_self();
    Request **last = &requests;
    while (*last)
        last = &(*last)->next;
    *last = r;
    thread_wake(thread);
    while (!r->done) {
        unlock(&parts_lock);
        thread_sleep(FOREVER);
        lock(&parts_lock);
    }
    unlock(&parts_lock);
}

void check_other_thread(const char *call)
{
    Thread *self = thread_self();

    if (self && self == atomic_load(&drivers_thread))
        kernel_crash("%s called in the thread \"drivers\"", call);
}

void drivers_init(void)
{
    parts_init();
}

static bool is_in(Driver *const list[], const Driver *d)
{
    while (*list && *list != d)
        list++;
    return *list != NULL;
}

/* A copy of the list where each comes after the one it uses; otherwise in the same order. */
static Driver *const *in_order(Driver *const list[])
{
    int count = 0, done = 0;

    while (list[count])
        count++;
    Driver **ordered = mem_alloc((size_t)(count + 1) * sizeof *ordered);
    if (!ordered)
        kernel_crash("no memory for the list of drivers");
    ordered[0] = NULL;
    while (done < count) {
        Driver *next = NULL, *waiting = NULL;

        for (int i = 0; i < count && !next; i++) {
            if (is_in(ordered, list[i]))
                continue;
            if (!list[i]->uses || is_in(ordered, list[i]->uses))
                next = list[i];
            else
                waiting = list[i];
        }
        if (!next)
            kernel_crash("driver %s uses %s, which can't start before it", waiting->part.name,
                         waiting->uses->part.name);
        ordered[done++] = next;
        ordered[done] = NULL;
    }
    return ordered;
}

void drivers_start(Driver *const list[])
{
    if (atomic_load(&drivers_thread))
        kernel_crash("drivers_start called twice");
    Driver *const *ordered = in_order(list);

    lock(&parts_lock);
    bool too_late = atomic_load(&stopping);
    if (!too_late) {
        for (int i = 0; ordered[i]; i++)
            part_add_driver_locked(&ordered[i]->part);
        parts_close_locked();
        drivers = ordered;
        atomic_store(&drivers_thread,
                     thread_create("drivers", run_drivers, NULL, DRIVERS_STACK_SIZE,
                                   PRIORITY_NORMAL));
    }
    unlock(&parts_lock);
    if (too_late)
        return;
    if (!atomic_load(&drivers_thread))
        kernel_crash("cannot create the drivers' thread");

    Request r = { .what = REQUEST_START };
    ask(&r);
}

void drivers_stop(void)
{
    check_other_thread("drivers_stop");
    lock(&parts_lock); /* so that drivers_start sees it or has already started the thread */
    atomic_store(&stopping, true);
    unlock(&parts_lock);

    Request r = { .what = REQUEST_STOP };
    ask(&r);
}

bool drivers_started(void)
{
    return atomic_load(&drivers_thread) != NULL;
}

void drivers_wake(void)
{
    thread_wake(atomic_load(&drivers_thread));
}

void drivers_give(const char *type, DeviceEvents *events)
{
    Request r = { .what = REQUEST_GIVE, .type = type, .events = events };

    lock(&parts_lock); /* so that drivers_start comes before or after */
    bool started = drivers_started();
    if (!started) /* there are no devices yet */
        type_set_events(type, events);
    unlock(&parts_lock);
    if (started)
        ask(&r);
}

/* May run in an interrupt: no lock. */
void driver_ask_restart(Driver *driver)
{
    Thread *thread = atomic_load(&drivers_thread);

    atomic_store(&driver->state.asked, true);
    if (thread)
        thread_wake(thread);
}

Driver *driver_next(Driver *previous)
{
    lock(&parts_lock);
    Driver *const *next = drivers;
    unlock(&parts_lock);

    if (previous) {
        while (*next && *next != previous)
            next++;
        if (*next)
            next++;
    }
    return *next;
}

bool device_exists(const char *type)
{
    bool exists = false;

    lock(&parts_lock);
    for (int i = 0; drivers[i] && !exists; i++) {
        const Driver *d = drivers[i];

        exists = d->type && strcmp(d->type, type) == 0 && works(d) && d->state.devices;
    }
    unlock(&parts_lock);
    return exists;
}

Error driver_begin(Driver *driver)
{
    lock(&parts_lock);
    bool accepts = driver->state.open && works(driver);
    if (accepts)
        driver->state.calls++;
    unlock(&parts_lock);
    return accepts ? OK : ERROR_GONE;
}

void driver_end(Driver *driver)
{
    lock(&parts_lock);
    driver_call_ended(driver);
    unlock(&parts_lock);
}

void driver_call_ended(Driver *driver)
{
    if (driver->state.calls == 0)
        kernel_crash("driver %s: a call ended that hadn't begun", driver->part.name);
    if (--driver->state.calls == 0 && !driver->state.open)
        drivers_wake(); /* it may be in wait_for_calls() */
}

Recovery recovery_begin(Driver *driver)
{
    lock(&parts_lock);
    Recovery r = { .driver = driver, .seen = driver->state.starts };
    unlock(&parts_lock);
    return r;
}

bool driver_retry(Recovery *r, Error e)
{
    Driver *d = r->driver;
    Request request = { .recovery = *r };

    check_other_thread("driver_retry");
    if (e == ERROR_NO_ANSWER) {
        request.what = REQUEST_RETRY;
    } else if (e == ERROR_GONE) {
        lock(&parts_lock);
        PartPhase phase = d->part.status.phase;
        bool restarted = d->state.starts != r->seen;
        r->seen = d->state.starts;
        unlock(&parts_lock);
        if (phase != PART_RESTARTING)
            return phase == PART_WORKING && restarted && !atomic_load(&stopping);
        request.what = REQUEST_WAIT;
    } else {
        if (e == ERROR_DISK_DAMAGED)
            part_count_error(&d->part, e);
        return false;
    }
    ask(&request);
    *r = request.recovery;
    return request.works;
}

Error driver_restart(Driver *driver)
{
    Request r = { .what = REQUEST_RESTART, .recovery = { .driver = driver } };

    check_other_thread("driver_restart");
    ask(&r);
    if (r.works)
        return OK;

    PartStatus status;
    part_status(&driver->part, &status);
    return status.phase == PART_FAILED ? status.error : ERROR_GONE;
}
