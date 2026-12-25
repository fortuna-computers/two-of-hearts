/* The drivers: starting, stopping and restarting them. Their devices are in device.c. */
#include "driver.h"

#include <inttypes.h>

#include "driver_internal.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"

#define STACK 8192
#define SLOW_CALL_MS 10000
/* If a driver asks for a restart again this soon, the last one didn't help: the next step. */
#define ASKED_AGAIN_US (60 * 1000000ull)

Lock drivers_lock;

/* All starts, stops and restarts happen in this thread, one at a time. It never ends, so that
 * waking it is always safe. */
static _Atomic(Thread *) drivers_thread;

static Driver *const no_drivers[] = { NULL };
static Driver *const *drivers = no_drivers; /* the list; changes once, under the lock */
static atomic_bool stopping;                /* drivers_stop was called */

/* What other threads ask of the thread "drivers". It is on the stack of the one that waits. */
typedef struct Request Request;
struct Request {
    enum { REQUEST_START, REQUEST_STOP, REQUEST_RETRY, REQUEST_WAIT, REQUEST_RESTART } what;
    Recovery recovery; /* for the last three */
    bool works;        /* the answer: that driver is working */
    bool done;
    Thread *thread;
    Request *next;
};
static Request *requests; /* the oldest first */

/* The compiler complains here if an error has no text. */
const char *error_text(Error e)
{
    switch (e) {
    case OK: return "ok";
    case ERROR_BAD_REQUEST: return "bad request";
    case ERROR_NOT_SUPPORTED: return "not supported";
    case ERROR_NO_MEMORY: return "not enough memory";
    case ERROR_GONE: return "not there any more";
    case ERROR_NO_ANSWER: return "not answering";
    case ERROR_DISK_DAMAGED: return "disk damaged there";
    case ERROR_NETWORK_TRY_LATER: return "nothing to do now, try later";
    case ERROR_NETWORK_PORT_IN_USE: return "port in use";
    case ERROR_NETWORK_REFUSED: return "connection refused";
    case ERROR_NETWORK_NOT_FOUND: return "name not found";
    case ERROR_NETWORK_UNREACHABLE: return "unreachable";
    case ERROR_NETWORK_CONNECTION_LOST: return "connection lost";
    case ERROR_WIFI_WRONG_PASSWORD: return "wrong password";
    case ERROR_WIFI_NOT_IN_RANGE: return "network not in range";
    case ERROR_BLUETOOTH_NOT_PAIRED: return "not paired";
    case ERROR_NVRAM_NO_VALUE: return "no such value";
    case ERROR_NVRAM_FULL: return "no room for the value";
    case ERROR_I2C_NOBODY: return "no chip at this address";
    }
    return "unknown error";
}

/* ---- One driver. From here to the requests, all runs in the thread "drivers". Only it changes
 * a driver's status, running, open and starts, so it reads them without the lock. ---- */

static bool works(const Driver *d)
{
    return d->state.status.phase == DRIVER_WORKING;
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

    lock(&drivers_lock);
    while (d->state.calls > 0) {
        unlock(&drivers_lock);
        if (!thread_sleep(SLOW_CALL_MS) && !logged) {
            log_error("drivers", "%s: still waiting for a call to end", d->name);
            logged = true;
        }
        lock(&drivers_lock);
    }
    unlock(&drivers_lock);
}

/* From now on, no new calls. With drivers_lock held. */
static void close_driver(Driver *d)
{
    d->state.open = false;
    for (Device *device = d->state.devices; device; device = device->next)
        device->gone = true;
}

/* Leaves the phase alone if it fails: fail_unfinished() decides that. */
static void start_driver(Driver *d)
{
    DriverStatus *status = &d->state.status;
    Driver *below = d->uses;

    if (below && !works(below)) {
        lock(&drivers_lock);
        status->error = below->state.status.error;
        status->cause = below->state.status.cause ? below->state.status.cause : below;
        unlock(&drivers_lock);
        return;
    }

    lock(&drivers_lock);
    d->state.running = d->state.open = true;
    d->state.starts++;
    status->error = OK;
    status->cause = NULL;
    unlock(&drivers_lock);
    atomic_store(&d->state.asked, false); /* this start is what it asked for */

    uint64_t start_us = time_now_us();
    Error e = d->start();
    if (e == OK) {
        log_info("drivers", "%s: started (%" PRIu64 " ms)", d->name,
                 (time_now_us() - start_us) / 1000);
        lock(&drivers_lock);
        status->phase = DRIVER_WORKING;
        unlock(&drivers_lock);
        return;
    }

    /* It should have removed its devices, but a module must never keep one of a failed driver. */
    lock(&drivers_lock);
    status->error = e;
    close_driver(d);
    unlock(&drivers_lock);
    wait_for_calls(d);
    devices_remove_all(d, false);
    lock(&drivers_lock);
    d->state.running = false;
    unlock(&drivers_lock);
}

/* ---- Several drivers ---- */

/* Marks as failed those that a start or restart left without working. */
static void fail_unfinished(void)
{
    for (int i = 0; drivers[i]; i++) {
        DriverStatus *status = &drivers[i]->state.status;

        if (status->phase != DRIVER_STARTING && status->phase != DRIVER_RESTARTING)
            continue;
        lock(&drivers_lock);
        status->phase = DRIVER_FAILED;
        unlock(&drivers_lock);
        if (status->cause)
            log_error("drivers", "%s: failed: %s failed", drivers[i]->name, status->cause->name);
        else
            log_error("drivers", "%s: failed: %s", drivers[i]->name, error_text(status->error));
    }
}

/* Stops base and all that depend on it (NULL: every driver), and gives them the new phase. */
static void stop_group(Driver *base, DriverPhase phase)
{
    int count = 0;

    lock(&drivers_lock);
    for (; drivers[count]; count++)
        if (depends_on(drivers[count], base)) {
            drivers[count]->state.status.phase = phase;
            close_driver(drivers[count]);
        }
    unlock(&drivers_lock);

    /* All of them before the first stop: a call to one may be using another. */
    for (int i = 0; i < count; i++)
        if (depends_on(drivers[i], base))
            wait_for_calls(drivers[i]);

    for (int i = count - 1; i >= 0; i--) {
        Driver *d = drivers[i];

        if (!depends_on(d, base) || !d->state.running)
            continue;
        d->stop();
        devices_remove_all(d, phase == DRIVER_RESTARTING);
        lock(&drivers_lock);
        d->state.running = false;
        unlock(&drivers_lock);
    }
}

static void restart_group(Driver *base)
{
    stop_group(base, DRIVER_RESTARTING);
    for (int i = 0; drivers[i] && !atomic_load(&stopping); i++)
        if (depends_on(drivers[i], base))
            start_driver(drivers[i]);
}

/* For a driver that works but is of no use. */
static void give_up(Driver *d)
{
    log_error("drivers", "%s: failed: %s", d->name, error_text(ERROR_NO_ANSWER));
    for (int i = 0; drivers[i]; i++) {
        Driver *above = drivers[i];

        if (above == d || !depends_on(above, d) || !works(above))
            continue;
        log_error("drivers", "%s: failed: %s failed", above->name, d->name);
        lock(&drivers_lock);
        above->state.status.error = ERROR_NO_ANSWER;
        above->state.status.cause = d;
        unlock(&drivers_lock);
    }
    lock(&drivers_lock);
    d->state.status.error = ERROR_NO_ANSWER;
    d->state.status.cause = NULL;
    unlock(&drivers_lock);
    stop_group(d, DRIVER_FAILED);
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
            log_error("drivers", "%s: still not working, restarting %s", d->name, base->name);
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
        lock(&drivers_lock);
        drivers[i]->state.status.phase = DRIVER_STARTING;
        unlock(&drivers_lock);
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
    if (r->step == 0)
        log_error("drivers", "%s: not answering, restarting", d->name);
    r->step = recover(d, r->step);
}

static void restart_by_hand(Driver *d)
{
    Driver *base = d;

    for (Driver *below = d; below; below = below->uses)
        if (below->state.status.phase == DRIVER_FAILED)
            base = below;
    log_info("drivers", "%s: restarting by hand", base->name);
    base->state.asked_step = 0;
    d->state.asked_step = 0;
    restart_group(base);
    if (!atomic_load(&stopping))
        fail_unfinished();
}

static void handle(Request *r)
{
    if (r->what == REQUEST_STOP) {
        stop_group(NULL, DRIVER_STOPPED);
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
        break;
    }
}

static void handle_asked(Driver *d)
{
    if (!works(d)) /* it is about its previous life */
        return;
    if (d->state.asked_step > 0 && time_now_us() - d->state.asked_us < ASKED_AGAIN_US) {
        log_error("drivers", "%s: stopped by itself again too soon", d->name);
    } else {
        log_error("drivers", "%s: stopped by itself, restarting", d->name);
        d->state.asked_step = 0;
    }
    d->state.asked_step = recover(d, d->state.asked_step);
    d->state.asked_us = time_now_us();
}

static Request *next_request(void)
{
    lock(&drivers_lock);
    Request *r = requests;
    if (r)
        requests = r->next;
    unlock(&drivers_lock);
    return r;
}

static void answer(Request *r)
{
    Driver *d = r->recovery.driver;

    /* With the lock held until the end: once done is seen, the request and its thread may
     * no longer exist. */
    lock(&drivers_lock);
    if (d) {
        r->works = works(d) && !atomic_load(&stopping);
        r->recovery.seen = d->state.starts;
    }
    r->done = true;
    thread_wake(r->thread);
    unlock(&drivers_lock);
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
    lock(&drivers_lock);
    Thread *thread = atomic_load(&drivers_thread);
    if (!thread || (atomic_load(&stopping) && r->what != REQUEST_STOP)) {
        unlock(&drivers_lock);
        return;
    }
    r->thread = thread_self();
    Request **last = &requests;
    while (*last)
        last = &(*last)->next;
    *last = r;
    thread_wake(thread);
    while (!r->done) {
        unlock(&drivers_lock);
        thread_sleep(FOREVER);
        lock(&drivers_lock);
    }
    unlock(&drivers_lock);
}

/* That thread would wait for itself. */
static void check_other_thread(const char *call)
{
    Thread *self = thread_self();

    if (self && self == atomic_load(&drivers_thread))
        kernel_crash("%s called in the thread \"drivers\"", call);
}

void drivers_init(void)
{
    lock_init(&drivers_lock);
}

static void check_order(Driver *const list[])
{
    for (int i = 0; list[i]; i++) {
        int below = 0;

        while (below < i && list[below] != list[i]->uses)
            below++;
        if (list[i]->uses && below == i)
            kernel_crash("driver %s must come after %s", list[i]->name, list[i]->uses->name);
    }
}

void drivers_start(Driver *const list[])
{
    check_order(list);
    if (atomic_load(&drivers_thread))
        kernel_crash("drivers_start called twice");

    lock(&drivers_lock);
    bool too_late = atomic_load(&stopping);
    if (!too_late) {
        drivers = list;
        atomic_store(&drivers_thread,
                     thread_create("drivers", run_drivers, NULL, STACK, PRIORITY_NORMAL));
    }
    unlock(&drivers_lock);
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
    lock(&drivers_lock); /* so that drivers_start sees it or has already started the thread */
    atomic_store(&stopping, true);
    unlock(&drivers_lock);

    Request r = { .what = REQUEST_STOP };
    ask(&r);
}

bool drivers_started(void)
{
    return atomic_load(&drivers_thread) != NULL;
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
    lock(&drivers_lock);
    Driver *const *next = drivers;
    unlock(&drivers_lock);

    if (previous) {
        while (*next && *next != previous)
            next++;
        if (*next)
            next++;
    }
    return *next;
}

void driver_status(Driver *driver, DriverStatus *status)
{
    lock(&drivers_lock);
    *status = driver->state.status;
    unlock(&drivers_lock);
}

Error driver_begin(Driver *driver)
{
    lock(&drivers_lock);
    bool accepts = driver->state.open && works(driver);
    if (accepts)
        driver->state.calls++;
    unlock(&drivers_lock);
    return accepts ? OK : ERROR_GONE;
}

void driver_end(Driver *driver)
{
    lock(&drivers_lock);
    driver_call_ended(driver);
    unlock(&drivers_lock);
}

void driver_call_ended(Driver *driver)
{
    if (driver->state.calls == 0)
        kernel_crash("driver %s: a call ended that hadn't begun", driver->name);
    if (--driver->state.calls == 0 && !driver->state.open)
        thread_wake(atomic_load(&drivers_thread)); /* it may be in wait_for_calls() */
}

Recovery recovery_begin(Driver *driver)
{
    lock(&drivers_lock);
    Recovery r = { .driver = driver, .seen = driver->state.starts };
    unlock(&drivers_lock);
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
        lock(&drivers_lock);
        DriverPhase phase = d->state.status.phase;
        bool restarted = d->state.starts != r->seen;
        r->seen = d->state.starts;
        unlock(&drivers_lock);
        if (phase != DRIVER_RESTARTING)
            return phase == DRIVER_WORKING && restarted && !atomic_load(&stopping);
        request.what = REQUEST_WAIT;
    } else {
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

    DriverStatus status;
    driver_status(driver, &status);
    return status.phase == DRIVER_FAILED ? status.error : ERROR_GONE;
}
