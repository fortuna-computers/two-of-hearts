/* Borrowing the devices of a type from their module, with fake drivers. */
#include "devices/keyboard.h"
#include "kernel.h"
#include "test.h"

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

/* ---- What was told, as text: "m+left b~right" is the module that got the device left, and the
 * borrower that lost the device right to a restart ("-": for another reason). ---- */

static Lock events_lock;
static char events[512];

static void note(char who, char what, const Device *d)
{
    lock(&events_lock);
    size_t used = strlen(events);
    snprintf(events + used, sizeof events - used, "%s%c%c%s", used ? " " : "", who, what, d->name);
    unlock(&events_lock);
}

static bool nothing_told(void)
{
    lock(&events_lock);
    bool nothing = events[0] == '\0';
    unlock(&events_lock);
    return nothing;
}

static void check_events(int line, const char *expected)
{
    lock(&events_lock);
    if (strcmp(events, expected) != 0) {
        char text[1200];
        snprintf(text, sizeof text, "expected: %s\nfound:    %s\n", expected, events);
        test_print(text);
        test_check(false, __FILE__, line, "events");
    }
    events[0] = '\0';
    unlock(&events_lock);
}
#define EVENTS(expected) check_events(__LINE__, expected)

/* ---- The module and the borrower ---- */

typedef struct {
    char letter;
    Lock lock;           /* covers devices */
    Device *devices[4];  /* those it has now */
    atomic_int keys;     /* key events of a device it has */
    atomic_int strange;  /* and of others */
    atomic_bool slow_added, slow_removed; /* doesn't return while set */
    atomic_bool quiet;   /* doesn't note anything */
} Hearer;

static Hearer module = { .letter = 'm' }, borrower = { .letter = 'b' };

/* Changes the place that has `from` to `to`. False if there is none. */
static bool replace(Hearer *h, Device *from, Device *to)
{
    bool found = false;

    lock(&h->lock);
    for (int i = 0; i < 4 && !found; i++)
        if (h->devices[i] == from) {
            h->devices[i] = to;
            found = true;
        }
    unlock(&h->lock);
    return found;
}

static void added(Hearer *h, Device *d)
{
    CHECK(d->module_data == NULL);
    d->module_data = h;
    CHECK(replace(h, NULL, d));
    if (!atomic_load(&h->quiet))
        note(h->letter, '+', d);
    while (atomic_load(&h->slow_added))
        thread_sleep(1);
}

static void removed(Hearer *h, Device *d, bool restarting)
{
    CHECK(d->module_data == h);
    CHECK(replace(h, d, NULL));
    if (!atomic_load(&h->quiet))
        note(h->letter, restarting ? '~' : '-', d);
    while (atomic_load(&h->slow_removed))
        thread_sleep(1);
}

static void key(Hearer *h, Device *d)
{
    atomic_fetch_add(replace(h, d, d) ? &h->keys : &h->strange, 1);
}

static void module_added(Device *d) { added(&module, d); }
static void module_removed(Device *d, bool restarting) { removed(&module, d, restarting); }
static void module_key(Device *d, uint16_t k, bool pressed)
{
    (void)k;
    (void)pressed;
    key(&module, d);
}

static void borrower_added(Device *d) { added(&borrower, d); }
static void borrower_removed(Device *d, bool restarting) { removed(&borrower, d, restarting); }
static void borrower_key(Device *d, uint16_t k, bool pressed)
{
    (void)k;
    (void)pressed;
    key(&borrower, d);
}

static KeyboardEvents module_events = {
    { DEVICE_KEYBOARD, module_added, module_removed }, module_key
};
static KeyboardEvents borrower_events = {
    { DEVICE_KEYBOARD, borrower_added, borrower_removed }, borrower_key
};
/* These types have no module. */
static DeviceEvents mouse_borrower = { DEVICE_MOUSE, borrower_added, borrower_removed };
static DeviceEvents sound_borrower = { DEVICE_SOUND, borrower_added, borrower_removed };
static DeviceEvents serial_borrower = { DEVICE_SERIAL, borrower_added, borrower_removed };
static DeviceEvents rtc_borrower = { DEVICE_RTC, borrower_added, borrower_removed };

/* ---- The drivers ---- */

static Device *left, *right, *mouse, *sound;
static atomic_bool slow_start;
static atomic_bool sound_fails = true;

static Driver keyboard_driver, mouse_driver, sound_driver, serial_driver;

static Error start_keyboard(void)
{
    while (atomic_load(&slow_start))
        thread_sleep(1);
    left = device_add(&keyboard_driver, "left", NULL);
    right = device_add(&keyboard_driver, "right", NULL);
    return left && right ? OK : ERROR_NO_MEMORY;
}

static Error start_mouse(void)
{
    mouse = device_add(&mouse_driver, "mouse", NULL);
    return OK;
}

static Error start_sound(void)
{
    if (atomic_load(&sound_fails))
        return ERROR_NO_ANSWER;
    sound = device_add(&sound_driver, "sound", NULL);
    return OK;
}

static Error start_serial(void)
{
    return OK;
}

static void stop(void)
{
}

static Driver keyboard_driver = {
    .part = { .name = "keyboard" }, .type = DEVICE_KEYBOARD, .start = start_keyboard, .stop = stop
};
static Driver mouse_driver = {
    .part = { .name = "mouse" }, .type = DEVICE_MOUSE, .start = start_mouse, .stop = stop
};
static Driver sound_driver = {
    .part = { .name = "sound" }, .type = DEVICE_SOUND, .start = start_sound, .stop = stop
};
static Driver serial_driver = {
    .part = { .name = "serial" }, .type = DEVICE_SERIAL, .start = start_serial, .stop = stop
};
static Driver *const list[] = { &keyboard_driver, &mouse_driver, &sound_driver, &serial_driver,
                                NULL };

/* ---- Helpers ---- */

typedef struct {
    void (*run)(DeviceEvents *);
    atomic_bool done;
} Job;

static void run_job(void *arg)
{
    Job *job = arg;

    job->run(&borrower_events.common);
    atomic_store(&job->done, true);
}

static void in_thread(void (*run)(void *), void *arg)
{
    if (!thread_create("test", run, arg, 8192, PRIORITY_NORMAL))
        test_end();
}

/* A key of d goes to h and to nobody else. */
static void check_key(int line, Device *d, Hearer *h)
{
    Hearer *other = h == &module ? &borrower : &module;
    int before = atomic_load(&h->keys), other_before = atomic_load(&other->keys);

    keyboard_key_event(d, 4, true);
    test_check(atomic_load(&h->keys) == before + 1, __FILE__, line, "the key came");
    test_check(atomic_load(&other->keys) == other_before, __FILE__, line, "only to one");
}
#define KEY_GOES_TO(hearer, d) check_key(__LINE__, d, hearer)

/* ---- The tests, in order: the module has the keyboards at the end of each ---- */

static void test_before_start(void)
{
    /* Borrowed before its module registers, which then waits for its turn. */
    devices_borrow(&borrower_events.common);
    events_register(&module_events.common);
    CHECK(atomic_load(&registered_events[DEVICE_KEYBOARD]) == &borrower_events.common);
    devices_return(&borrower_events.common);
    CHECK(atomic_load(&registered_events[DEVICE_KEYBOARD]) == &module_events.common);

    devices_borrow(&mouse_borrower);
    drivers_start(list);
    EVENTS("m+left m+right b+mouse");
}

static void test_borrow_and_return(void)
{
    KEY_GOES_TO(&module, left);
    for (int i = 0; i < 2; i++) {
        devices_borrow(&borrower_events.common);
        EVENTS("m~right b+right m~left b+left");
        KEY_GOES_TO(&borrower, left);
        KEY_GOES_TO(&borrower, right);
        CHECK(device_begin(left) == OK);
        device_end(left);
        devices_return(&borrower_events.common);
        EVENTS("b~right m+right b~left m+left");
        KEY_GOES_TO(&module, left);
        KEY_GOES_TO(&module, right);
    }
}

static void test_no_module(void)
{
    devices_return(&mouse_borrower);
    EVENTS("b~mouse");
    CHECK(mouse->module_data == NULL);
    devices_borrow(&mouse_borrower);
    EVENTS("b+mouse");
    devices_return(&mouse_borrower);
    EVENTS("b~mouse");
}

static void test_no_device(void)
{
    devices_borrow(&rtc_borrower); /* not even a driver */
    devices_borrow(&serial_borrower);
    devices_return(&serial_borrower);
    devices_return(&rtc_borrower);

    /* A driver that has failed, and comes back while borrowed. */
    devices_borrow(&sound_borrower);
    EVENTS("");
    atomic_store(&sound_fails, false);
    CHECK(driver_restart(&sound_driver) == OK);
    EVENTS("b+sound");
    devices_return(&sound_borrower);
    EVENTS("b~sound");
}

static void test_changes_while_borrowed(void)
{
    devices_borrow(&borrower_events.common);
    EVENTS("m~right b+right m~left b+left");
    Device *third = device_add(&keyboard_driver, "third", NULL);
    CHECK(third != NULL);
    device_remove(left);
    EVENTS("b+third b-left");
    KEY_GOES_TO(&borrower, third);
    devices_return(&borrower_events.common);
    EVENTS("b~third m+third b~right m+right");
    KEY_GOES_TO(&module, third);
}

static void test_restart_while_borrowed(void)
{
    devices_borrow(&borrower_events.common);
    EVENTS("m~third b+third m~right b+right");
    CHECK(driver_restart(&keyboard_driver) == OK);
    EVENTS("b~third b~right b+left b+right");
    devices_return(&borrower_events.common);
    EVENTS("b~right m+right b~left m+left");
}

static void test_borrow_during_restart(void)
{
    Job job = { .run = devices_borrow };
    PartStatus s;

    atomic_store(&slow_start, true);
    driver_ask_restart(&keyboard_driver);
    do {
        thread_sleep(1);
        part_status(&keyboard_driver.part, &s);
    } while (s.phase != PART_RESTARTING);
    in_thread(run_job, &job);
    thread_sleep(20);
    CHECK(!atomic_load(&job.done));
    atomic_store(&slow_start, false);
    WAIT_FOR(atomic_load(&job.done));
    EVENTS("m~right m~left m+left m+right m~right b+right m~left b+left");
    devices_return(&borrower_events.common);
    EVENTS("b~right m+right b~left m+left");
}

/* The borrower gets the device only when the module's call has ended. */
static void test_call_in_progress(void)
{
    Job job = { .run = devices_borrow };

    CHECK(device_begin(right) == OK);
    in_thread(run_job, &job);
    WAIT_FOR(!nothing_told());
    thread_sleep(20);
    EVENTS("m~right");
    CHECK(!atomic_load(&job.done));
    device_end(right);
    WAIT_FOR(atomic_load(&job.done));
    EVENTS("b+right m~left b+left");
    devices_return(&borrower_events.common);
    EVENTS("b~right m+right b~left m+left");
}

static void add_third(void *arg)
{
    *(Device *_Atomic *)arg = device_add(&keyboard_driver, "third", NULL);
}

/* The module's added_event is still running when the borrow comes. */
static void test_borrow_during_add(void)
{
    Device *_Atomic third = NULL;
    Job job = { .run = devices_borrow };

    atomic_store(&module.slow_added, true);
    in_thread(add_third, &third);
    WAIT_FOR(!nothing_told());
    in_thread(run_job, &job);
    thread_sleep(20);
    EVENTS("m+third");
    CHECK(!atomic_load(&job.done));
    atomic_store(&module.slow_added, false);
    WAIT_FOR(atomic_load(&job.done) && atomic_load(&third));
    EVENTS("m~third b+third m~right b+right m~left b+left");
    device_remove(third);
    devices_return(&borrower_events.common);
    EVENTS("b-third b~right m+right b~left m+left");
}

/* The driver doesn't wait for whoever is being told of the device. */
static void test_removal_during_borrow(void)
{
    Device *third = device_add(&keyboard_driver, "third", NULL);
    Job lost = { .run = devices_borrow };

    /* While the module loses it: the borrower never hears of it. */
    atomic_store(&module.slow_removed, true);
    EVENTS("m+third");
    in_thread(run_job, &lost);
    WAIT_FOR(!nothing_told());
    device_remove(third);
    EVENTS("m~third");
    atomic_store(&module.slow_removed, false);
    WAIT_FOR(atomic_load(&lost.done));
    EVENTS("m~right b+right m~left b+left");
    devices_return(&borrower_events.common);
    EVENTS("b~right m+right b~left m+left");

    /* While the borrower gets it. */
    Job gone = { .run = devices_borrow };
    third = device_add(&keyboard_driver, "third", NULL);
    atomic_store(&borrower.slow_added, true);
    in_thread(run_job, &gone);
    WAIT_FOR(replace(&borrower, third, third));
    device_remove(third);
    thread_sleep(20);
    EVENTS("m+third m~third b+third");
    atomic_store(&borrower.slow_added, false);
    WAIT_FOR(atomic_load(&gone.done));
    EVENTS("b-third m~right b+right m~left b+left");
    devices_return(&borrower_events.common);
    EVENTS("b~right m+right b~left m+left");
}

static atomic_bool enough;

/* A keyboard that comes and goes all the time, with keys. */
static void plug_and_unplug(void *arg)
{
    while (!atomic_load(&enough)) {
        Device *d = device_add(&keyboard_driver, "loose", NULL);

        CHECK(d != NULL);
        if (d) {
            keyboard_key_event(d, 4, true);
            thread_sleep(0);
            keyboard_key_event(d, 4, false);
            device_remove(d);
        }
        thread_sleep(1);
    }
    atomic_store((atomic_bool *)arg, true);
}

/* added() and removed() check that each device comes once and goes once. */
static void test_all_at_once(void)
{
    atomic_bool ended = false;

    atomic_store(&module.quiet, true);
    atomic_store(&borrower.quiet, true);
    in_thread(plug_and_unplug, &ended);
    for (int i = 0; i < 200; i++) {
        devices_borrow(&borrower_events.common);
        CHECK(replace(&borrower, left, left) && replace(&borrower, right, right));
        thread_sleep(i % 3);
        devices_return(&borrower_events.common);
        CHECK(replace(&module, left, left) && replace(&module, right, right));
    }
    atomic_store(&enough, true);
    WAIT_FOR(atomic_load(&ended));
    atomic_store(&module.quiet, false);
    atomic_store(&borrower.quiet, false);

    for (int i = 0; i < 4; i++)
        CHECK(borrower.devices[i] == NULL);
    CHECK(replace(&module, NULL, NULL)); /* it has two of four places free */
}

static void test_stop_while_borrowed(void)
{
    devices_borrow(&borrower_events.common);
    EVENTS("m~right b+right m~left b+left");
    drivers_stop();
    EVENTS("b-right b-left");
    devices_return(&borrower_events.common);
    CHECK(atomic_load(&registered_events[DEVICE_KEYBOARD]) == &module_events.common);
    devices_borrow(&borrower_events.common);
    devices_return(&borrower_events.common);
    EVENTS("");
}

void kernel_main(void)
{
    lock_init(&events_lock);
    lock_init(&module.lock);
    lock_init(&borrower.lock);

    test_before_start();
    test_borrow_and_return();
    test_no_module();
    test_no_device();
    test_changes_while_borrowed();
    test_restart_while_borrowed();
    test_borrow_during_restart();
    test_call_in_progress();
    test_borrow_during_add();
    test_removal_during_borrow();
    test_all_at_once();
    test_stop_while_borrowed();
    test_end();
}
