/* For the tests of net: a Wi-Fi that does what the test says, and remembers what it was told. */
#ifndef WIFI_DRIVER_H
#define WIFI_DRIVER_H

#include "devices/wifi.h"
#include "test.h"

/* Covers all below. Held during the events, as in the emulator's driver. */
static Lock wifi_fake_lock;
static Device *wifi_device;
static char calls[1000]; /* in order: "country=BR on search stop join=home/password left off ". See each function */
static bool fake_on, fake_searching, fake_joining, fake_joined;
static Error on_error, search_error, join_error; /* what these calls give */
static int fake_signal = -50;

/* With the lock. */
static void note_call(const char *what)
{
    size_t used = strlen(calls);

    CHECK(used + strlen(what) + 2 < sizeof calls);
    snprintf(calls + used, sizeof calls - used, "%s ", what);
}

static Error set_on_fake(Device *d, bool on)
{
    (void)d;
    lock(&wifi_fake_lock);
    Error e = on ? on_error : OK;
    note_call(on ? "on" : "off");
    if (e == OK)
        fake_on = on;
    fake_searching = fake_joining = fake_joined = false;
    unlock(&wifi_fake_lock);
    return e;
}

static Error set_country_fake(Device *d, const char *code)
{
    char text[20];

    (void)d;
    lock(&wifi_fake_lock);
    CHECK(!fake_on && strlen(code) == 2);
    snprintf(text, sizeof text, "country=%s", code);
    note_call(text);
    unlock(&wifi_fake_lock);
    return OK;
}

static Error search_wifi_fake(Device *d, unsigned seconds)
{
    (void)d;
    lock(&wifi_fake_lock);
    CHECK(fake_on && !fake_searching && seconds == 30);
    note_call("search");
    Error e = search_error;
    fake_searching = e == OK;
    unlock(&wifi_fake_lock);
    return e;
}

static Error stop_search_fake(Device *d)
{
    (void)d;
    lock(&wifi_fake_lock);
    CHECK(fake_on);
    note_call("stop");
    fake_searching = false;
    unlock(&wifi_fake_lock);
    return OK;
}

static Error join_fake(Device *d, const char *name, const char *password)
{
    char text[120];

    (void)d;
    lock(&wifi_fake_lock);
    CHECK(fake_on && !fake_joined && !fake_joining && *name && strlen(name) <= 32);
    snprintf(text, sizeof text, "join=%s%s%s", name, password ? "/" : "", password ? password : "");
    note_call(text);
    Error e = join_error;
    fake_joining = e == OK;
    unlock(&wifi_fake_lock);
    return e;
}

/* Noted only if there was something to leave. */
static Error leave_fake(Device *d)
{
    (void)d;
    lock(&wifi_fake_lock);
    CHECK(fake_on);
    if (fake_joining || fake_joined)
        note_call("left");
    fake_joining = fake_joined = false;
    unlock(&wifi_fake_lock);
    return OK;
}

static Error signal_fake(Device *d, int *signal)
{
    (void)d;
    lock(&wifi_fake_lock);
    Error e = fake_joined ? OK : ERROR_BAD_REQUEST;
    *signal = fake_signal;
    unlock(&wifi_fake_lock);
    return e;
}

static Error start_wifi_fake(void);

static void stop_wifi_fake(void)
{
    lock(&wifi_fake_lock);
    fake_on = fake_searching = fake_joining = fake_joined = false;
    wifi_device = NULL;
    unlock(&wifi_fake_lock);
}

static WifiDriver wifi_fake_driver = {
    .common = { .part = { .name = "fake-wifi" }, .type = "wifi", .start = start_wifi_fake, .stop = stop_wifi_fake },
    .set_on = set_on_fake,
    .set_country = set_country_fake,
    .search = search_wifi_fake,
    .stop_search = stop_search_fake,
    .join = join_fake,
    .leave = leave_fake,
    .signal = signal_fake,
};

static Error start_wifi_fake(void)
{
    Device *d = device_add(&wifi_fake_driver.common, "fake Wi-Fi", NULL);

    lock(&wifi_fake_lock);
    wifi_device = d;
    unlock(&wifi_fake_lock);
    return d ? OK : ERROR_NO_MEMORY;
}

/* ---- What the test makes happen ---- */

static inline void hear(const char *name, int signal)
{
    WifiNetwork found = { .signal = signal, .needs_password = signal % 2 == 0 };

    snprintf(found.name, sizeof found.name, "%s", name);
    lock(&wifi_fake_lock);
    CHECK(fake_searching);
    wifi_nearby_event(wifi_device, &found);
    unlock(&wifi_fake_lock);
}

static inline void end_search(void)
{
    lock(&wifi_fake_lock);
    CHECK(fake_searching);
    fake_searching = false;
    wifi_search_ended_event(wifi_device);
    unlock(&wifi_fake_lock);
}

/* The answer to the last join. */
static inline void answer(Error e)
{
    lock(&wifi_fake_lock);
    CHECK(fake_joining);
    fake_joining = false;
    fake_joined = e == OK;
    wifi_joined_event(wifi_device, e);
    unlock(&wifi_fake_lock);
}

static inline void drop(void)
{
    lock(&wifi_fake_lock);
    CHECK(fake_joined);
    fake_joined = false;
    wifi_dropped_event(wifi_device);
    unlock(&wifi_fake_lock);
}

static inline void set_wifi_errors(Error on, Error search, Error join)
{
    lock(&wifi_fake_lock);
    on_error = on;
    search_error = search;
    join_error = join;
    unlock(&wifi_fake_lock);
}

static inline bool is_searching(void)
{
    lock(&wifi_fake_lock);
    bool searching = fake_searching;
    unlock(&wifi_fake_lock);
    return searching;
}

static inline bool is_joining(void)
{
    lock(&wifi_fake_lock);
    bool joining = fake_joining;
    unlock(&wifi_fake_lock);
    return joining;
}

static inline void forget_calls(void)
{
    lock(&wifi_fake_lock);
    calls[0] = '\0';
    unlock(&wifi_fake_lock);
}

static inline bool calls_are(const char *expected)
{
    lock(&wifi_fake_lock);
    bool same = strcmp(calls, expected) == 0;
    unlock(&wifi_fake_lock);
    return same;
}

/* Were exactly these the calls since the last time? */
static inline bool was_called(const char *expected)
{
    lock(&wifi_fake_lock);
    bool same = strcmp(calls, expected) == 0;
    if (!same) {
        test_print("called: ");
        test_print(calls);
        test_print("\n");
    }
    calls[0] = '\0';
    unlock(&wifi_fake_lock);
    return same;
}

/* They come soon, and no other. */
#define CALLED(expected)              \
    do {                              \
        WAIT_SOON(calls_are(expected)); \
        CHECK(was_called(expected));  \
    } while (0)

#endif
