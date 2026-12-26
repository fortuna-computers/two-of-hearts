/* The emulator's Wi-Fi: three invented networks, one for each result of joining. Joining one
 * connects the network driver's wifi interface. */
#include "devices/wifi.h"

#include <string.h>

#include "log.h"
#include "pc.h"
#include "platform.h"

#define STACK 8192
#define REPORT_US (100 * 1000)   /* between two networks of a search */
#define ROUND_US (1000 * 1000)   /* a search reports all of them this often */
#define JOIN_US (500 * 1000)
#define JITTER_DB 3
#define NOT_DUE UINT64_MAX

typedef struct {
    const char *name;
    int signal;
    bool needs_password;
    const char *password; /* the one that works; NULL with needs_password: none does */
} Invented;

static const Invented networks[] = {
    { "Hearts", -45, true, "twoofhearts" },
    { "Cafe", -65, false, NULL },
    { "Neighbor", -85, true, NULL },
};
#define NETWORKS ((int)(sizeof networks / sizeof networks[0]))

/* Covers all below, and is held during the events. Taken before the network's lock. */
static Lock wifi_lock;
static Device *device;
static Thread *thread;  /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */

static bool radio_on;
static char country[3]; /* "" until set; nothing depends on it */
static int joined = -1; /* in networks, or -1 */

static struct {
    bool running;
    uint64_t end_us, round_us, report_us; /* this round's start, and the next report */
    int next;                             /* in networks */
} search;

static struct {
    bool running;
    uint64_t end_us;
    int network; /* in networks, -1 for a name that isn't there */
    Error result;
} joining;

/* ---- What the thread does when it is due. With the lock held ---- */

static int present_signal(int network)
{
    uint8_t random;

    random_bytes(&random, sizeof random);
    return networks[network].signal + random % (2 * JITTER_DB + 1) - JITTER_DB;
}

static void report_next(void)
{
    const Invented *n = &networks[search.next];
    WifiNetwork found = { .signal = present_signal(search.next),
                          .needs_password = n->needs_password };

    strcpy(found.name, n->name);
    if (++search.next < NETWORKS) {
        search.report_us += REPORT_US;
    } else {
        search.next = 0;
        search.round_us += ROUND_US;
        search.report_us = search.round_us + REPORT_US;
    }
    wifi_nearby_event(device, &found);
}

static void end_joining(void)
{
    joining.running = false;
    if (joining.result != OK) {
        wifi_joined_event(device, joining.result);
        return;
    }
    joined = joining.network;
    log_info("wifi", "joined %s", networks[joined].name);
    wifi_joined_event(device, OK);
    network_set_connected(NETWORK_WIFI, true);
}

/* Does one thing that is due. False if nothing is. */
static bool do_due(uint64_t now_us)
{
    if (joining.running && now_us >= joining.end_us) {
        end_joining();
        return true;
    }
    if (!search.running)
        return false;
    /* A report that was due before the end still comes when the thread is late. */
    if (now_us >= search.report_us && search.report_us < search.end_us) {
        report_next();
        return true;
    }
    if (now_us >= search.end_us) {
        search.running = false;
        wifi_search_ended_event(device);
        return true;
    }
    return false;
}

static uint64_t next_due_us(void)
{
    uint64_t due_us = joining.running ? joining.end_us : NOT_DUE;

    if (search.running) {
        uint64_t search_us = search.report_us < search.end_us ? search.report_us : search.end_us;
        if (search_us < due_us)
            due_us = search_us;
    }
    return due_us;
}

static void run_wifi(void *arg)
{
    (void)arg;
    lock(&wifi_lock);
    while (!stopper) {
        uint64_t now_us = time_now_us();

        if (do_due(now_us))
            continue;
        uint64_t due_us = next_due_us();
        unlock(&wifi_lock);
        thread_sleep(due_us == NOT_DUE ? FOREVER : (uint32_t)((due_us - now_us + 999) / 1000));
        lock(&wifi_lock);
    }
    thread = NULL;
    thread_wake(stopper);
    unlock(&wifi_lock);
}

/* ---- The calls ---- */

/* With the lock held. Makes the thread see a new time. */
static void wake(void)
{
    if (thread) /* not yet, in the module's added_event() */
        thread_wake(thread);
}

/* With the lock held. Leaves the network and gives up joining, without events. */
static void disconnect(void)
{
    joining.running = false;
    if (joined >= 0)
        log_info("wifi", "left %s", networks[joined].name);
    joined = -1;
    network_set_connected(NETWORK_WIFI, false);
}

static Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&wifi_lock);
    if (radio_on && !on) {
        search.running = false;
        disconnect();
    }
    radio_on = on;
    unlock(&wifi_lock);
    return OK;
}

static bool is_capital(char c)
{
    return c >= 'A' && c <= 'Z';
}

static Error set_country(Device *d, const char *code)
{
    (void)d;
    lock(&wifi_lock);
    bool good = !radio_on && code && is_capital(code[0]) && is_capital(code[1]) && !code[2];
    if (good)
        memcpy(country, code, sizeof country);
    unlock(&wifi_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error start_search(Device *d, unsigned seconds)
{
    (void)d;
    lock(&wifi_lock);
    bool good = radio_on && !search.running && seconds > 0;
    if (good) {
        uint64_t now_us = time_now_us();

        search.running = true;
        search.end_us = now_us + (uint64_t)seconds * 1000000;
        search.round_us = now_us;
        search.report_us = now_us + REPORT_US;
        search.next = 0;
        wake();
    }
    unlock(&wifi_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error stop_search(Device *d)
{
    (void)d;
    lock(&wifi_lock);
    bool good = radio_on;
    if (good)
        search.running = false;
    unlock(&wifi_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static int find_network(const char *name)
{
    for (int i = 0; i < NETWORKS; i++)
        if (strcmp(networks[i].name, name) == 0)
            return i;
    return -1;
}

static Error join_result(int network, const char *password)
{
    if (network < 0)
        return ERROR_WIFI_NOT_IN_RANGE;

    const Invented *n = &networks[network];
    if (!n->needs_password)
        return OK;
    return n->password && password && strcmp(password, n->password) == 0
               ? OK
               : ERROR_WIFI_WRONG_PASSWORD;
}

static Error join(Device *d, const char *name, const char *password)
{
    size_t length = name ? strnlen(name, sizeof((WifiNetwork *)0)->name) : 0;

    (void)d;
    lock(&wifi_lock);
    bool good = radio_on && length > 0 && length < sizeof((WifiNetwork *)0)->name;
    if (good) {
        disconnect();
        joining.running = true;
        joining.end_us = time_now_us() + JOIN_US;
        joining.network = find_network(name);
        joining.result = join_result(joining.network, password);
        wake();
    }
    unlock(&wifi_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error leave(Device *d)
{
    (void)d;
    lock(&wifi_lock);
    bool good = radio_on;
    if (good)
        disconnect();
    unlock(&wifi_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error read_signal(Device *d, int *signal)
{
    (void)d;
    lock(&wifi_lock);
    bool good = joined >= 0;
    if (good)
        *signal = present_signal(joined);
    unlock(&wifi_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

/* ---- For the emulator itself ---- */

void wifi_init(void)
{
    lock_init(&wifi_lock);
}

void wifi_drop(void)
{
    lock(&wifi_lock);
    if (joined >= 0) {
        log_info("wifi", "%s dropped", networks[joined].name);
        joined = -1;
        network_set_connected(NETWORK_WIFI, false);
        wifi_dropped_event(device);
    }
    unlock(&wifi_lock);
}

/* ---- Start and stop ---- */

static Error start(void);

static void stop(void)
{
    lock(&wifi_lock);
    radio_on = false;
    search.running = false;
    disconnect();
    stopper = thread_self();
    wake();
    while (thread) {
        unlock(&wifi_lock);
        thread_sleep(FOREVER);
        lock(&wifi_lock);
    }
    stopper = NULL;
    unlock(&wifi_lock);
}

WifiDriver wifi_driver = {
    .common = { .part = { .name = "wifi" }, .type = DEVICE_WIFI, .start = start, .stop = stop },
    .set_on = set_on,
    .set_country = set_country,
    .search = start_search,
    .stop_search = stop_search,
    .join = join,
    .leave = leave,
    .signal = read_signal,
};

static Error start(void)
{
    lock(&wifi_lock);
    memset(country, 0, sizeof country);
    unlock(&wifi_lock);

    device = device_add(&wifi_driver.common, "PC Wi-Fi", NULL);
    if (!device)
        return ERROR_NO_MEMORY;

    lock(&wifi_lock);
    thread = thread_create("wifi", run_wifi, NULL, STACK, PRIORITY_HIGH);
    bool created = thread != NULL;
    unlock(&wifi_lock);
    if (created)
        return OK;
    device_remove(device);
    return ERROR_NO_MEMORY;
}
