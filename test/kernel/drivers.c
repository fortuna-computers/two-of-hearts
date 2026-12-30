/* The drivers' common part, with fake drivers: one start, faults of all kinds, one stop. */
#include "driver.h"

#include "kernel.h"
#include "test.h"

/* ---- What happened, as text: "bus.start rtc.start +rtc". Stopping is ".stop", a device
 * that comes "+", one that goes "-", or "~" because of a restart. ---- */

static Lock events_lock;
static char events[1024];

static void note(const char *before, const char *name, const char *after)
{
    lock(&events_lock);
    size_t used = strlen(events);
    snprintf(events + used, sizeof events - used, "%s%s%s%s", used ? " " : "", before, name, after);
    unlock(&events_lock);
}

static void check_events(int line, const char *expected)
{
    lock(&events_lock);
    if (strcmp(events, expected) != 0) {
        char text[2200];
        snprintf(text, sizeof text, "expected: %s\nfound:    %s\n", expected, events);
        test_print(text);
        test_check(false, __FILE__, line, "events");
    }
    events[0] = '\0';
    unlock(&events_lock);
}
#define EVENTS(expected) check_events(__LINE__, expected)

/* ---- The fake drivers ---- */

typedef struct {
    Driver common;
    const char *device;       /* announced at each start, or NULL */
    atomic_int failing_starts; /* how many starts will fail */
    atomic_int silent;        /* its calls don't answer until: */
    atomic_bool slow;         /* its calls don't end while this is set */
    atomic_bool slow_start;
    atomic_int calls;         /* running now */
    Device *added;
    PartCounts seen; /* when the counts were last checked */
} Fake;

enum { ANSWERS, UNTIL_START, UNTIL_START_BELOW, FOR_EVER };

static Fake bus, rtc, codec, disk, bad, above_bad, wifi, graphics;

static Fake *const all[] = { &bus, &rtc, &codec, &disk, &bad, &above_bad, &wifi, &graphics };
#define FAKES (sizeof all / sizeof all[0])

static Error start(Fake *f)
{
    note("", f->common.part.name, ".start");
    while (atomic_load(&f->slow_start))
        thread_sleep(1);
    if (atomic_load(&f->failing_starts) > 0) {
        atomic_fetch_sub(&f->failing_starts, 1);
        return ERROR_NO_ANSWER;
    }
    if (atomic_load(&f->silent) == UNTIL_START)
        atomic_store(&f->silent, ANSWERS);
    for (size_t i = 0; i < FAKES; i++)
        if (all[i]->common.uses == &f->common && atomic_load(&all[i]->silent) == UNTIL_START_BELOW)
            atomic_store(&all[i]->silent, ANSWERS);
    if (f->device) {
        f->added = device_add(&f->common, f->device, f);
        CHECK(f->added != NULL);
    }
    return OK;
}

static void stop(Fake *f)
{
    CHECK(atomic_load(&f->calls) == 0);
    note("", f->common.part.name, ".stop");
}

#define FAKE(id, the_type, below, the_device)                                    \
    static Error start_##id(void) { return start(&id); }                         \
    static void stop_##id(void) { stop(&id); }                                   \
    static Fake id = {                                                           \
        .common = { .part = { .name = #id }, .type = the_type, .uses = below,    \
                    .start = start_##id, .stop = stop_##id },                    \
        .device = the_device,                                                    \
    }

#define LONG_NAME "a name of more than forty-seven characters, which has to be cut"

FAKE(bus, NULL, NULL, NULL);
FAKE(rtc, "rtc", &bus.common, "rtc");
FAKE(codec, "sound", &bus.common, "codec");
FAKE(disk, "disk", NULL, "card");
FAKE(bad, "keyboard", NULL, "never");
FAKE(above_bad, "mouse", &bad.common, "never");
FAKE(wifi, "wifi", NULL, LONG_NAME);
FAKE(graphics, "graphics", NULL, "graphics");

/* bus and bad come after a driver that uses them. */
static Driver *const list[] = { &rtc.common,       &bus.common, &codec.common, &disk.common,
                                &above_bad.common, &bad.common, &wifi.common,  &graphics.common,
                                NULL };
static Driver *const in_order[] = { &bus.common, &rtc.common,       &codec.common, &disk.common,
                                    &bad.common, &above_bad.common, &wifi.common,  &graphics.common,
                                    NULL };

/* The only call the fakes have. */
static Error call(Device *d)
{
    Fake *f = d->driver_data;

    atomic_fetch_add(&f->calls, 1);
    while (atomic_load(&f->slow))
        thread_sleep(1);
    atomic_fetch_sub(&f->calls, 1);
    return atomic_load(&f->silent) == ANSWERS ? OK : ERROR_NO_ANSWER;
}

/* ---- The module, the same for all types ---- */

static Lock module_lock;

/* Where the last device of this type that was announced is kept. With module_lock held. */
static Device **current(const char *type)
{
    static struct {
        const char *type;
        Device *device;
    } all[10];
    int i = 0;

    while (all[i].type && strcmp(all[i].type, type) != 0)
        i++;
    all[i].type = type;
    return &all[i].device;
}

static void added_event(Device *d)
{
    note("+", d->name, "");
    lock(&module_lock);
    *current(d->driver->type) = d;
    unlock(&module_lock);

    CHECK(device_begin(d) == OK);
    Error e = strcmp(d->driver->type, "graphics") == 0 ? call(d) : OK;
    device_end(d);
    if (e == ERROR_NO_ANSWER)
        driver_ask_restart(d->driver);
}

static void removed_event(Device *d, bool restarting)
{
    lock(&module_lock);
    if (*current(d->driver->type) == d)
        *current(d->driver->type) = NULL;
    unlock(&module_lock);
    CHECK(device_begin(d) == ERROR_GONE);
    note(restarting ? "~" : "-", d->name, "");
}

/* For the test's own thread: the drivers' thread tells the module at any time. */
static Device *kept(const char *type)
{
    lock(&module_lock);
    Device *d = *current(type);
    unlock(&module_lock);
    return d;
}

static void keep(const char *type, Device *d)
{
    lock(&module_lock);
    *current(type) = d;
    unlock(&module_lock);
}

static Error try(Fake *f)
{
    lock(&module_lock);
    Device *d = *current(f->common.type);
    Error e = d ? device_begin(d) : ERROR_GONE;
    unlock(&module_lock);
    if (e == OK) {
        e = call(d);
        device_end(d);
    }
    return e;
}

static Error request(Fake *f)
{
    Recovery r = recovery_begin(&f->common);
    Error e;

    do
        e = try(f);
    while (driver_retry(&r, e));
    return e;
}

/* ---- Helpers ---- */

static bool has_status(Fake *f, PartPhase phase, Error error, Fake *cause)
{
    PartStatus s;

    part_status(&f->common.part, &s);
    return s.phase == phase && s.error == error && s.cause == (cause ? &cause->common.part : NULL);
}

/* What was counted since the last check, as text: "codec 1/2" is 1 error and 2 restarts. */
static void check_counts(int line, const char *expected)
{
    char found[256] = "", text[600];

    for (size_t i = 0; i < FAKES; i++) {
        PartCounts now;
        size_t used = strlen(found);

        part_counts(&all[i]->common.part, &now);
        unsigned errors = now.errors - all[i]->seen.errors;
        unsigned restarts = now.restarts - all[i]->seen.restarts;
        if (errors || restarts)
            snprintf(found + used, sizeof found - used, "%s%s %u/%u", used ? " " : "",
                     all[i]->common.part.name, errors, restarts);
        all[i]->seen = now;
    }
    if (strcmp(found, expected) != 0) {
        snprintf(text, sizeof text, "expected: %s\nfound:    %s\n", expected, found);
        test_print(text);
        test_check(false, __FILE__, line, "counts");
    }
}
#define COUNTS(expected) check_counts(__LINE__, expected)

static unsigned starts(Fake *f)
{
    return recovery_begin(&f->common).seen;
}

/* Waits until the condition is true; the test's time limit catches it if it never is. */
#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

typedef struct {
    Fake *fake;
    Error error;
    atomic_bool done;
} Job;

static void run_request(void *arg)
{
    Job *job = arg;

    job->error = request(job->fake);
    atomic_store(&job->done, true);
}

static void run_stop(void *arg)
{
    drivers_stop();
    atomic_store((atomic_bool *)arg, true);
}

static void in_thread(void (*run)(void *), void *arg)
{
    if (!thread_create("test", run, arg, 8192, PRIORITY_NORMAL))
        test_end();
}

/* ---- The tests, in order: each leaves all as it found it ---- */

static void test_error_texts(void)
{
    const char *unknown = error_text((Error)1000);
    int count = 0;

    while (strcmp(error_text((Error)count), unknown) != 0) {
        for (int i = 0; i < count; i++)
            CHECK(strcmp(error_text((Error)i), error_text((Error)count)) != 0);
        count++;
    }
    CHECK(count > ERROR_NO_ANSWER);
    CHECK(strcmp(error_text(ERROR_NO_ANSWER), "not answering") == 0);
}

static void test_before_start(void)
{
    CHECK(driver_next(NULL) == NULL);
    CHECK(driver_begin(&bus.common) == ERROR_GONE);
    CHECK(device_add(&bus.common, "early", NULL) == NULL);
    CHECK(driver_restart(&bus.common) == ERROR_GONE);
    CHECK(has_status(&bus, PART_STOPPED, OK, NULL));
    COUNTS("");
}

static void test_start(void)
{
    atomic_store(&bad.failing_starts, 1);
    atomic_store(&graphics.silent, UNTIL_START_BELOW); /* nothing below: until the test says */
    drivers_start(list);

    CHECK(kept("rtc") && kept("sound") && kept("disk"));
    CHECK(has_status(&bus, PART_WORKING, OK, NULL));
    CHECK(has_status(&bad, PART_FAILED, ERROR_NO_ANSWER, NULL));
    CHECK(has_status(&above_bad, PART_FAILED, ERROR_NO_ANSWER, &bad));
    CHECK(device_add(&bad.common, "late", NULL) == NULL);

    /* A type without a module, and a name that is too long. */
    CHECK(has_status(&wifi, PART_WORKING, OK, NULL));
    CHECK(device_events(wifi.added) == NULL);
    CHECK(strlen(wifi.added->name) == sizeof wifi.added->name - 1);
    CHECK(strncmp(wifi.added->name, LONG_NAME, sizeof wifi.added->name - 1) == 0);

    Driver *d = NULL;
    for (int i = 0; in_order[i]; i++)
        CHECK((d = driver_next(d)) == in_order[i]);
    CHECK(driver_next(d) == NULL);
}

/* Its added_event got no answer and asked for a restart, twice: the second is too soon. */
static void test_ask_during_start(void)
{
    WAIT_FOR(has_status(&graphics, PART_FAILED, ERROR_NO_ANSWER, NULL));
    CHECK(starts(&graphics) == 2);
    atomic_store(&graphics.silent, ANSWERS);
    CHECK(driver_restart(&graphics.common) == OK); /* after it, the failure is all over */
    EVENTS("bus.start rtc.start +rtc codec.start +codec disk.start +card bad.start "
           "wifi.start graphics.start +graphics "
           "graphics.stop ~graphics graphics.start +graphics graphics.stop -graphics "
           "graphics.start +graphics");
    /* Nothing for above_bad, which was never started. */
    COUNTS("bad 1/0 graphics 2/2");
}

static void test_two_devices(void)
{
    Device *first = disk.added;
    Device *second = device_add(&disk.common, "stick", &disk);

    CHECK(second && request(&disk) == OK);
    CHECK(device_begin(first) == OK);
    device_end(first);
    device_remove(second);
    CHECK(device_begin(first) == OK);
    device_end(first);
    CHECK(request(&disk) == ERROR_GONE); /* the module kept only the second */
    keep("disk", first);
    CHECK(request(&disk) == OK);
    EVENTS("+stick -stick");
    COUNTS("");
}

static void test_removal_during_call(void)
{
    Job job = { .fake = &disk };

    disk.added = device_add(&disk.common, "stick", &disk);
    atomic_store(&disk.slow, true);
    in_thread(run_request, &job);
    WAIT_FOR(atomic_load(&disk.calls) == 1);
    device_remove(disk.added); /* call() still reads the device, which the build with
                                  ThreadSanitizer also checks */
    EVENTS("+stick -stick");
    CHECK(!atomic_load(&job.done));
    atomic_store(&disk.slow, false);
    WAIT_FOR(atomic_load(&job.done));
    CHECK(job.error == OK);
    COUNTS("");
}

static void test_removal_inside_call(void)
{
    Device *d = device_add(&disk.common, "stick", &disk);

    CHECK(driver_begin(&disk.common) == OK);
    CHECK(device_begin(d) == OK);
    device_remove(d);
    CHECK(strcmp(d->name, "stick") == 0);
    device_end(d);
    driver_end(&disk.common);
    EVENTS("+stick -stick");
    CHECK(driver_restart(&disk.common) == OK); /* brings the card back */
    EVENTS("disk.stop ~card disk.start +card");
    COUNTS("disk 0/1");
}

static void test_no_answer_once(void)
{
    atomic_store(&codec.silent, UNTIL_START);
    CHECK(request(&codec) == OK);
    EVENTS("codec.stop ~codec codec.start +codec");
    COUNTS("codec 1/1");
}

/* The fault is in the bus: the rtc, which uses it too, restarts, and the disk doesn't. */
static void test_fault_below(void)
{
    atomic_store(&codec.silent, UNTIL_START_BELOW);
    CHECK(request(&codec) == OK);
    EVENTS("codec.stop ~codec codec.start +codec "
           "codec.stop ~codec rtc.stop ~rtc bus.stop "
           "bus.start rtc.start +rtc codec.start +codec");
    COUNTS("bus 0/1 rtc 0/1 codec 1/2");
}

static void test_no_answer_ever(void)
{
    atomic_store(&rtc.silent, FOR_EVER);
    CHECK(request(&rtc) == ERROR_NO_ANSWER);
    CHECK(has_status(&rtc, PART_FAILED, ERROR_NO_ANSWER, NULL));
    CHECK(has_status(&bus, PART_WORKING, OK, NULL));
    CHECK(has_status(&codec, PART_WORKING, OK, NULL));
    CHECK(request(&rtc) == ERROR_GONE);
    CHECK(driver_begin(&rtc.common) == ERROR_GONE);

    lock(&events_lock);
    CHECK(strstr(events, "rtc.stop -rtc") != NULL);
    events[0] = '\0';
    unlock(&events_lock);

    atomic_store(&rtc.silent, ANSWERS);
    CHECK(driver_restart(&rtc.common) == OK);
    CHECK(request(&rtc) == OK);
    EVENTS("rtc.start +rtc");
    COUNTS("bus 0/1 rtc 1/3 codec 0/1");
}

static void test_restart_that_fails(void)
{
    atomic_store(&codec.silent, UNTIL_START);
    atomic_store(&codec.failing_starts, 1);
    CHECK(request(&codec) == OK);
    EVENTS("codec.stop ~codec codec.start "
           "rtc.stop ~rtc bus.stop bus.start rtc.start +rtc codec.start +codec");
    COUNTS("bus 0/1 rtc 0/1 codec 2/2");

    /* The one below doesn't come back: all that use it fail, and by hand it goes first. */
    atomic_store(&codec.silent, UNTIL_START);
    atomic_store(&codec.failing_starts, 1);
    atomic_store(&bus.failing_starts, 2);
    CHECK(request(&codec) == ERROR_NO_ANSWER);
    CHECK(has_status(&bus, PART_FAILED, ERROR_NO_ANSWER, NULL));
    CHECK(has_status(&rtc, PART_FAILED, ERROR_NO_ANSWER, &bus));
    CHECK(has_status(&codec, PART_FAILED, ERROR_NO_ANSWER, &bus));
    CHECK(driver_restart(&codec.common) == ERROR_NO_ANSWER);
    EVENTS("codec.stop ~codec codec.start rtc.stop ~rtc bus.stop bus.start bus.start");
    COUNTS("bus 2/2 codec 2/1");
    atomic_store(&codec.failing_starts, 0);
    CHECK(driver_restart(&codec.common) == OK);
    EVENTS("bus.start rtc.start +rtc codec.start +codec");
    COUNTS("bus 0/1 rtc 0/1 codec 0/1");
}

/* Two threads with the same fault, and a third that finds the driver restarting. */
static void test_one_restart_for_all(void)
{
    Job first = { .fake = &codec }, second = { .fake = &codec }, third = { .fake = &codec };

    atomic_store(&codec.slow, true);
    atomic_store(&codec.silent, UNTIL_START);
    in_thread(run_request, &first);
    in_thread(run_request, &second);
    WAIT_FOR(atomic_load(&codec.calls) == 2);
    atomic_store(&codec.slow_start, true);
    atomic_store(&codec.slow, false);
    WAIT_FOR(has_status(&codec, PART_RESTARTING, OK, NULL));
    in_thread(run_request, &third);
    thread_sleep(20);
    CHECK(!atomic_load(&first.done) && !atomic_load(&second.done) && !atomic_load(&third.done));
    atomic_store(&codec.slow_start, false);
    WAIT_FOR(atomic_load(&first.done) && atomic_load(&second.done) && atomic_load(&third.done));
    CHECK(first.error == OK && second.error == OK && third.error == OK);
    EVENTS("codec.stop ~codec codec.start +codec");
    COUNTS("codec 1/1");
}

static void test_retry_answers(void)
{
    Recovery r = recovery_begin(&codec.common);

    CHECK(!driver_retry(&r, OK));
    CHECK(!driver_retry(&r, ERROR_BAD_REQUEST));
    CHECK(!driver_retry(&r, ERROR_GONE)); /* no restart was the reason */
    CHECK(!driver_retry(&r, ERROR_NETWORK_REFUSED));
    COUNTS("");

    /* A restart that came and went between the request and the question. */
    CHECK(driver_restart(&codec.common) == OK);
    CHECK(driver_retry(&r, ERROR_GONE));
    CHECK(!driver_retry(&r, ERROR_GONE));
    EVENTS("codec.stop ~codec codec.start +codec");
    COUNTS("codec 0/1");

    PartCounts before, after;
    r = recovery_begin(&disk.common);
    part_counts(&disk.common.part, &before);
    CHECK(before.last_error == OK);
    uint64_t start_us = time_now_us();
    CHECK(!driver_retry(&r, ERROR_DISK_DAMAGED));
    part_counts(&disk.common.part, &after);
    CHECK(after.last_error == ERROR_DISK_DAMAGED);
    CHECK(after.last_error_us >= start_us && after.last_error_us <= time_now_us());
    COUNTS("disk 1/0");
}

/* stop() itself checks that no call is running. */
static void test_restart_waits_for_call(void)
{
    Job job = { .fake = &codec };

    atomic_store(&codec.slow, true);
    in_thread(run_request, &job);
    WAIT_FOR(atomic_load(&codec.calls) == 1);
    driver_ask_restart(&codec.common);
    WAIT_FOR(has_status(&codec, PART_RESTARTING, OK, NULL));
    thread_sleep(20);
    EVENTS("");
    CHECK(try(&codec) == ERROR_GONE);
    atomic_store(&codec.slow, false);
    WAIT_FOR(has_status(&codec, PART_WORKING, OK, NULL));
    WAIT_FOR(atomic_load(&job.done));
    CHECK(job.error == OK);
    EVENTS("codec.stop ~codec codec.start +codec");
    COUNTS("codec 1/1");
}

/* Asking again soon goes one driver further down, and fails after the last. */
static void test_ask_restart_again(void)
{
    unsigned before = starts(&rtc);

    driver_ask_restart(&rtc.common);
    WAIT_FOR(starts(&rtc) == before + 1 && has_status(&rtc, PART_WORKING, OK, NULL));
    EVENTS("rtc.stop ~rtc rtc.start +rtc");
    COUNTS("rtc 1/1");

    driver_ask_restart(&rtc.common);
    WAIT_FOR(starts(&rtc) == before + 2 && has_status(&codec, PART_WORKING, OK, NULL));
    EVENTS("codec.stop ~codec rtc.stop ~rtc bus.stop "
           "bus.start rtc.start +rtc codec.start +codec");
    COUNTS("bus 0/1 rtc 1/1 codec 0/1");

    driver_ask_restart(&rtc.common);
    WAIT_FOR(has_status(&rtc, PART_FAILED, ERROR_NO_ANSWER, NULL));
    CHECK(driver_restart(&rtc.common) == OK);
    CHECK(has_status(&bus, PART_WORKING, OK, NULL));
    EVENTS("rtc.stop -rtc rtc.start +rtc");
    COUNTS("rtc 1/1");

    /* A restart by hand begins anew. */
    driver_ask_restart(&rtc.common);
    WAIT_FOR(starts(&rtc) == before + 4 && has_status(&rtc, PART_WORKING, OK, NULL));
    EVENTS("rtc.stop ~rtc rtc.start +rtc");
    COUNTS("rtc 1/1");
}

/* Nothing below the bus: the second time it fails. */
static void test_ask_restart(void)
{
    unsigned before = starts(&bus);

    driver_ask_restart(&bus.common);
    WAIT_FOR(starts(&bus) == before + 1 && has_status(&codec, PART_WORKING, OK, NULL));
    EVENTS("codec.stop ~codec rtc.stop ~rtc bus.stop "
           "bus.start rtc.start +rtc codec.start +codec");
    COUNTS("bus 1/1 rtc 0/1 codec 0/1");

    driver_ask_restart(&bus.common);
    WAIT_FOR(has_status(&bus, PART_FAILED, ERROR_NO_ANSWER, NULL));
    WAIT_FOR(has_status(&codec, PART_FAILED, ERROR_NO_ANSWER, &bus));
    CHECK(driver_restart(&bus.common) == OK);
    EVENTS("codec.stop -codec rtc.stop -rtc bus.stop "
           "bus.start rtc.start +rtc codec.start +codec");
    COUNTS("bus 1/1 rtc 0/1 codec 0/1");
}

static void test_stop_during_restart(void)
{
    Job job = { .fake = &disk };
    atomic_bool stopped = false;
    unsigned before = starts(&disk);

    atomic_store(&disk.slow_start, true);
    atomic_store(&disk.silent, UNTIL_START);
    in_thread(run_request, &job);
    /* Not just restarting: a stop that comes before the start would leave the disk out. */
    WAIT_FOR(starts(&disk) == before + 1);
    in_thread(run_stop, &stopped);
    thread_sleep(20);
    CHECK(!atomic_load(&stopped));
    atomic_store(&disk.slow_start, false);
    drivers_stop(); /* two threads at once */
    drivers_stop();
    WAIT_FOR(atomic_load(&stopped) && atomic_load(&job.done));
    CHECK(job.error == ERROR_NO_ANSWER);
    EVENTS("disk.stop ~card disk.start +card "
           "graphics.stop -graphics wifi.stop disk.stop -card codec.stop -codec rtc.stop -rtc bus.stop");

    CHECK(has_status(&bus, PART_STOPPED, OK, NULL));
    CHECK(request(&codec) == ERROR_GONE);
    CHECK(driver_restart(&codec.common) == ERROR_GONE);
    driver_ask_restart(&codec.common);
    thread_sleep(20);
    EVENTS("");
    COUNTS("disk 1/1");
}

void kernel_main(void)
{
    static DeviceEvents modules[] = {
        { "graphics", added_event, removed_event }, { "keyboard", added_event, removed_event },
        { "mouse", added_event, removed_event },  { "sound", added_event, removed_event },
        { "disk", added_event, removed_event },   { "rtc", added_event, removed_event },
    };

    lock_init(&events_lock);
    lock_init(&module_lock);
    for (size_t i = 0; i < sizeof modules / sizeof modules[0]; i++)
        events_register(&modules[i]);

    test_error_texts();
    test_before_start();
    test_start();
    test_ask_during_start();
    test_two_devices();
    test_removal_during_call();
    test_removal_inside_call();
    test_no_answer_once();
    test_fault_below();
    test_no_answer_ever();
    test_restart_that_fails();
    test_one_restart_for_all();
    test_retry_answers();
    test_restart_waits_for_call();
    test_ask_restart_again();
    test_ask_restart();
    test_stop_during_restart();
    test_end();
}
