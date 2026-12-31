#include "net/wifi.h"

#include <stdatomic.h>
#include <string.h>

#include "log.h"
#include "monocypher.h"
#include "net/internal.h"
#include "platform_limits.h"
#include "resolver.h"

#define SECOND_US UINT64_C(1000000)
#define SEARCH_S 30                  /* each search. It is made again as long as somebody wants it */
#define SEARCH_AGAIN_US (5 * SECOND_US) /* after the driver refused one */
#define RADIO_AGAIN_US (60 * SECOND_US) /* the same for turning it on */
#define CHOOSING_US (4 * SECOND_US)  /* enough for all the channels */
#define JOINING_US (35 * SECOND_US)  /* the driver promises an answer in 30 */
#define WAIT_MAX_S 60
#define PASSWORD_TRIES 3 /* a weak signal looks like a wrong password */

/* net_lock covers all below, and each step of the thread has it, but during the driver's calls. Only the thread
 * changes the state, but for what `forget_connection` does when the device goes away. */
WifiState wifi_state;
const char *const wifi_state_names[] = { "off", "idle", "choosing", "joining", "connected", "waiting", NULL };
const char *wifi_network_name;

static Device *device;   /* or NULL */
static unsigned arrival; /* of the device: another number for each one, so that a late answer is known as such */
static char country_given[sizeof wifi_settings.country];
static uint64_t radio_again_us;

static bool nearby_wanted;
static bool searching; /* the driver is */
static uint64_t search_again_us;

static KnownNetwork *current;  /* WIFI_JOINING and WIFI_CONNECTED: the one. NULL there: it was removed */
static KnownNetwork *first;    /* to be joined with its new password, or being joined so; or NULL */
static KnownNetwork *previous; /* where a first join that fails goes back to, or NULL */
static KnownNetwork *last_used;
static unsigned tries;    /* of the first join, that said "wrong password" */
static uint64_t until_us; /* CHOOSING, JOINING and WAITING */
static unsigned wait_s = 1;

/* What the events left for the thread. */
static bool search_ended, joined, dropped;
static Error joined_error;

static bool address_changed; /* of the present network, since it was given to the driver */

static Lock starting; /* held while the thread is started */
static _Atomic(Thread *) thread;

/* ---- The driver's calls: from call_begin to call_end without net_lock ---- */

typedef struct {
    Device *device;
    unsigned arrival;
} Call;

/* False: there is no device, or it is just going away. net_lock is still held, for what has to change in the
 * same moment; then unlock it. */
static bool call_begin(Call *c)
{
    *c = (Call){ .device = device, .arrival = arrival };
    return device && device_begin(device) == OK;
}

/* Takes net_lock again. ERROR_GONE: it isn't the same device any more, and all was forgotten. */
static Error call_end(const Call *c, Error e)
{
    device_end(c->device);
    lock(&net_lock);
    return device && arrival == c->arrival ? e : ERROR_GONE;
}

Error net_wifi_signal(int *signal)
{
    Call c;

    lock(&net_lock);
    bool begun = call_begin(&c);
    unlock(&net_lock);
    if (!begun)
        return ERROR_GONE;
    Error e = wifi_signal(c.device, signal);
    device_end(c.device);
    return e;
}

/* ---- The state ---- */

static void set_state(WifiState state, KnownNetwork *network)
{
    wifi_state = state;
    current = network;
    wifi_network_name = network ? network->name : NULL;
}

static void set_away(KnownNetwork *k)
{
    if (k->state == KNOWN_JOINING || k->state == KNOWN_CONNECTED)
        known_set_state(k, KNOWN_AWAY, k->error);
}

/* The radio is off, or its device is gone. A first join begins again when it is back. */
static void forget_connection(void)
{
    for (KnownNetwork *k = known_networks; k; k = k->next)
        set_away(k);
    set_state(WIFI_OFF, NULL);
    previous = NULL;
    tries = 0;
    wait_s = 1;
    searching = search_ended = joined = dropped = false;
    search_again_us = 0;
    nearby_forget_all();
}

/* Is there one to join by itself? */
static bool any_worked(void)
{
    const KnownNetwork *k = known_networks;

    while (k && !k->worked)
        k = k->next;
    return k != NULL;
}

/* Looks for the known ones. */
static void choose(uint64_t now)
{
    for (KnownNetwork *k = known_networks; k; k = k->next)
        k->heard = k->tried = false;
    set_state(any_worked() ? WIFI_CHOOSING : WIFI_IDLE, NULL);
    until_us = now + CHOOSING_US;
}

/* ---- Joining ---- */

/* Without net_lock. */
static void give_address(const NetworkInterface *interface)
{
    Device *network;
    Error e = net_begin(&network);

    if (e == OK) {
        e = network_set_interface(network, interface);
        net_end(network);
    }
    if (e != OK && e != ERROR_GONE && !(e == ERROR_NOT_SUPPORTED && interface->automatic))
        log_error("net", "Wi-Fi doesn't take its address: %s", error_text(e));
}

/* An error of the driver's call is looked at as one of its event. False: not now, since the device is going away. */
static bool join(KnownNetwork *k, uint64_t now)
{
    char name[WIFI_NAME_SIZE], password[WIFI_PASSWORD_SIZE];
    Call c;

    if (!call_begin(&c))
        return false;
    if (current && current != k)
        set_away(current);
    set_state(WIFI_JOINING, k);
    if (k->state != KNOWN_FAILED) /* another password failed. That is shown until this one works */
        known_set_state(k, KNOWN_JOINING, k->error);
    k->tried = true;
    until_us = now + JOINING_US;
    strcpy(name, k->name); /* it may be removed meanwhile */
    strcpy(password, k == first ? k->new_password : k->password);
    NetworkInterface interface = k->interface;
    address_changed = false;
    bool stop_search = searching && !nearby_wanted;
    searching &= !stop_search;
    unlock(&net_lock);

    if (stop_search)
        wifi_stop_search(c.device);
    wifi_leave(c.device); /* so that no event of the present network comes any more */
    lock(&net_lock);
    joined = dropped = false;
    if (stop_search)
        search_ended = false;
    unlock(&net_lock);
    give_address(&interface);
    Error e = wifi_join(c.device, name, *password ? password : NULL);
    crypto_wipe(password, sizeof password);
    e = call_end(&c, e);
    if (e != OK && e != ERROR_GONE) {
        joined = true;
        joined_error = e;
    }
    return true;
}

/* The strongest known one that was heard and not tried; or, if none was heard, the last one used, which may be
 * hidden. NULL: none is left. */
static KnownNetwork *pick(void)
{
    KnownNetwork *best = NULL;
    bool any_heard = false;

    for (KnownNetwork *k = known_networks; k; k = k->next) {
        if (!k->worked || !k->heard)
            continue;
        any_heard = true;
        if (!k->tried && (!best || k->signal > best->signal))
            best = k;
    }
    return any_heard || !last_used || last_used->tried ? best : last_used;
}

static bool join_next(uint64_t now)
{
    KnownNetwork *k = pick();

    if (k)
        return join(k, now);
    set_state(WIFI_WAITING, NULL);
    until_us = now + wait_s * SECOND_US;
    wait_s = wait_s * 2 < WAIT_MAX_S ? wait_s * 2 : WAIT_MAX_S;
    return true;
}

/* To the network before the first join, or to any other. */
static void go_back(uint64_t now)
{
    KnownNetwork *k = previous;

    previous = NULL;
    choose(now);
    if (k)
        join(k, now);
}

static void end_first(KnownNetwork *k, Error e, uint64_t now)
{
    if (e == ERROR_WIFI_WRONG_PASSWORD && ++tries < PASSWORD_TRIES) {
        join(k, now);
        return;
    }
    log_error("net", "Wi-Fi: %s not joined: %s", k->name, error_text(e));
    first = NULL;
    crypto_wipe(k->new_password, sizeof k->new_password);
    set_state(WIFI_IDLE, NULL);
    known_set_state(k, KNOWN_FAILED, e);
    known_limit_failed();
    go_back(now);
}

static void end_well(KnownNetwork *k)
{
    if (k == first) {
        memcpy(k->password, k->new_password, sizeof k->password);
        crypto_wipe(k->new_password, sizeof k->new_password);
        k->worked = true;
        first = NULL;
        known_save(k);
    }
    log_info("net", "Wi-Fi: joined %s", k->name);
    previous = NULL;
    last_used = k;
    wait_s = 1;
    set_state(WIFI_CONNECTED, k);
    known_set_state(k, KNOWN_CONNECTED, OK);
}

/* What the driver answered. */
static void end_joining(Error e, uint64_t now)
{
    KnownNetwork *k = current;

    if (!k || wifi_state != WIFI_JOINING)
        return; /* it was removed */
    if (e == OK) {
        end_well(k);
    } else if (k == first) {
        end_first(k, e, now);
    } else {
        if (k->error != e) /* not at each try */
            log_error("net", "Wi-Fi: %s not joined: %s", k->name, error_text(e));
        known_set_state(k, KNOWN_AWAY, e);
        set_state(WIFI_IDLE, NULL);
        join_next(now);
    }
}

/* Leaves the network, or gives up joining. False: not now. */
static bool leave(void)
{
    Call c;

    if (!call_begin(&c))
        return false;
    unlock(&net_lock);
    Error e = call_end(&c, wifi_leave(c.device));
    joined = dropped = false;
    return e != ERROR_GONE;
}

/* ---- The steps of the thread. Each returns whether it did something, and then all are tried again ---- */

static bool turn_off(void)
{
    Call c;

    if (!call_begin(&c))
        return false;
    unlock(&net_lock);
    Error e = call_end(&c, wifi_set_on(c.device, false));
    if (e == ERROR_GONE)
        return true;
    if (e != OK)
        log_error("net", "Wi-Fi doesn't turn off: %s", error_text(e));
    forget_connection();
    return true;
}

static bool give_country(void)
{
    char code[sizeof country_given];
    Call c;

    if (!call_begin(&c))
        return false;
    strcpy(country_given, wifi_settings.country); /* also if it is refused: once is enough */
    strcpy(code, country_given);
    unlock(&net_lock);
    Error e = call_end(&c, wifi_set_country(c.device, code));
    if (e != OK && e != ERROR_GONE)
        log_error("net", "Wi-Fi doesn't take the country %s: %s", code, error_text(e));
    return true;
}

static bool turn_on(uint64_t now)
{
    Call c;

    if (!call_begin(&c))
        return false;
    wifi_state = WIFI_IDLE;
    unlock(&net_lock);
    Error e = call_end(&c, wifi_set_on(c.device, true));
    if (e == OK) {
        choose(now);
    } else if (e != ERROR_GONE) {
        log_error("net", "Wi-Fi doesn't turn on: %s", error_text(e));
        forget_connection();
        radio_again_us = now + RADIO_AGAIN_US;
    }
    return true;
}

static bool wants_radio(void)
{
    return device && net_can_save && wifi_settings.on;
}

/* The country can only be given while the radio is off. */
static bool follow_settings(uint64_t now)
{
    bool new_country = wifi_settings.country[0] && strcmp(wifi_settings.country, country_given) != 0;

    if (wifi_state != WIFI_OFF)
        return (!wants_radio() || new_country) && turn_off();
    if (!wants_radio() || now < radio_again_us)
        return false;
    return new_country ? give_country() : turn_on(now);
}

static bool wants_search(void)
{
    return wifi_state != WIFI_OFF && (nearby_wanted || wifi_state == WIFI_CHOOSING);
}

static bool follow_search(uint64_t now)
{
    Call c;

    if (search_ended)
        searching = search_ended = false;
    bool wanted = wants_search();
    if (wifi_state == WIFI_OFF || wanted == searching || (wanted && now < search_again_us) || !call_begin(&c))
        return false;
    searching = wanted;
    unlock(&net_lock);
    Error e = call_end(&c, wanted ? wifi_search(c.device, SEARCH_S) : wifi_stop_search(c.device));
    if (e == ERROR_GONE)
        return true;
    if (!wanted)
        search_ended = false; /* none comes after the call */
    if (wanted && e != OK) {
        log_error("net", "Wi-Fi doesn't search: %s", error_text(e));
        searching = false;
        search_again_us = now + SEARCH_AGAIN_US;
    }
    return true;
}

static bool follow_events(uint64_t now)
{
    if (joined) {
        joined = false;
        end_joining(joined_error, now);
        return true;
    }
    if (!dropped)
        return false;
    dropped = false;
    if (wifi_state == WIFI_CONNECTED && current) {
        log_info("net", "Wi-Fi: lost %s", current->name);
        set_away(current);
        choose(now);
    }
    return true;
}

/* What programs asked for: another network, or that the present one or the last one goes. */
static bool follow_requests(uint64_t now)
{
    if (first && !(wifi_state == WIFI_JOINING && current == first)) {
        if (wifi_state == WIFI_CONNECTED)
            previous = current;
        return join(first, now);
    }
    if ((wifi_state == WIFI_CHOOSING || wifi_state == WIFI_WAITING) && !any_worked()) {
        set_state(WIFI_IDLE, NULL);
        return true;
    }
    if ((wifi_state != WIFI_JOINING && wifi_state != WIFI_CONNECTED) || current)
        return false;
    if (!leave())
        return false;
    go_back(now);
    return true;
}

static bool follow_address(void)
{
    if (!address_changed || !current)
        return false;
    NetworkInterface interface = current->interface;
    address_changed = false;
    unlock(&net_lock);
    give_address(&interface);
    lock(&net_lock);
    return true;
}

static bool follow_time(uint64_t now)
{
    if (now < until_us)
        return false;
    if (wifi_state == WIFI_CHOOSING)
        return join_next(now);
    if (wifi_state == WIFI_WAITING) {
        choose(now);
        return true;
    }
    if (wifi_state != WIFI_JOINING || !leave())
        return false;
    if (current)
        log_error("net", "Wi-Fi: no answer about %s", current->name);
    end_joining(ERROR_WIFI_NOT_IN_RANGE, now);
    return true;
}

static bool take_step(uint64_t now)
{
    if (follow_settings(now) || follow_search(now))
        return true;
    if (wifi_state != WIFI_OFF &&
        (follow_events(now) || follow_requests(now) || follow_address() || follow_time(now)))
        return true;
    return wifi_saved_follow(); /* last, since the card may be slow */
}

static uint64_t earlier(uint64_t a, uint64_t b)
{
    return a < b ? a : b;
}

/* When there is something to do, if nothing happens before. */
static uint64_t next_us(uint64_t now)
{
    uint64_t next = nearby_expire(now);

    if (wifi_state == WIFI_OFF && wants_radio())
        next = earlier(next, radio_again_us);
    if (wants_search() && !searching)
        next = earlier(next, search_again_us);
    if (wifi_state == WIFI_CHOOSING || wifi_state == WIFI_JOINING || wifi_state == WIFI_WAITING)
        next = earlier(next, until_us);
    return next;
}

static void run_wifi(void *arg)
{
    (void)arg;
    wifi_saved_read();
    lock(&net_lock);
    for (;;) {
        uint64_t now = net_now_us();

        if (take_step(now))
            continue;
        uint64_t next = next_us(now);
        unlock(&net_lock);
        /* A wake that came meanwhile counts. What is late waits only for the device to go away. */
        thread_sleep(next == UINT64_MAX ? FOREVER : next <= now ? 1 : (uint32_t)((next - now) / 1000 + 1));
        lock(&net_lock);
    }
}

void net_wifi_wake(void)
{
    Thread *t = atomic_load(&thread);

    if (t)
        thread_wake(t);
}

/* When there are both a device and the settings. So a computer without Wi-Fi pays nothing for it. */
static void start_or_wake(void)
{
    lock(&net_lock);
    bool needed = device && net_can_save;
    unlock(&net_lock);
    if (!needed)
        return;
    lock(&starting);
    if (!atomic_load(&thread))
        atomic_store(&thread, thread_create("net-wifi", run_wifi, NULL, NET_WIFI_STACK_SIZE, PRIORITY_NORMAL));
    unlock(&starting);
    if (atomic_load(&thread))
        net_wifi_wake();
    else
        log_error("net", "no memory for the thread of Wi-Fi");
}

/* ---- For the databases. With net_lock ---- */

void net_wifi_want_nearby(bool wanted)
{
    lock(&net_lock);
    nearby_wanted = wanted;
    net_wifi_wake();
    unlock(&net_lock);
}

Error net_wifi_can_join(void)
{
    if (!device)
        return ERROR_GONE;
    if (!wifi_settings.on)
        return ERROR_BAD_REQUEST;
    return first && !first->removed ? ERROR_IN_USE : OK;
}

void net_wifi_join_first(KnownNetwork *k)
{
    first = k;
    tries = 0;
    known_set_state(k, KNOWN_JOINING, k->error);
}

void net_wifi_address_changed(const KnownNetwork *k)
{
    if (current && (!k || k == current)) {
        address_changed = true;
        net_wifi_wake();
    }
}

void net_wifi_forget(const KnownNetwork *k)
{
    if (current == k)
        set_state(wifi_state, NULL);
    if (first == k)
        first = NULL;
    if (previous == k)
        previous = NULL;
    if (last_used == k)
        last_used = NULL;
}

/* ---- The driver's events ---- */

static void added_event(Device *d)
{
    lock(&net_lock);
    bool is_first = !device;
    if (is_first) {
        device = d;
        arrival++;
        country_given[0] = '\0';
        radio_again_us = 0;
        net_wifi_changed();
    }
    unlock(&net_lock);
    if (is_first)
        start_or_wake();
    else
        log_error("net", "%s isn't used: there is another Wi-Fi", d->name);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&net_lock);
    if (device == d) {
        device = NULL;
        forget_connection();
        net_wifi_changed();
        net_wifi_wake();
    }
    unlock(&net_lock);
}

static void nearby_event(Device *d, const WifiNetwork *network)
{
    if (!wifi_name_is_right(network->name))
        return;
    lock(&net_lock);
    if (d == device && wifi_state != WIFI_OFF) {
        KnownNetwork *k = known_find(network->name);

        if (k) {
            k->heard = true;
            k->signal = network->signal;
        }
        nearby_heard(network);
        net_wifi_wake(); /* it knows when this one goes */
    }
    unlock(&net_lock);
}

/* With this, the thread looks at it. */
static void note(Device *d, bool *what, Error e)
{
    lock(&net_lock);
    if (d == device) {
        *what = true;
        if (what == &joined)
            joined_error = e;
        net_wifi_wake();
    }
    unlock(&net_lock);
}

static void search_ended_event(Device *d)
{
    note(d, &search_ended, OK);
}

static void joined_event(Device *d, Error e)
{
    note(d, &joined, e);
}

static void dropped_event(Device *d)
{
    note(d, &dropped, OK);
}

static WifiEvents events = {
    .common = { "wifi", added_event, removed_event },
    .nearby_event = nearby_event,
    .search_ended_event = search_ended_event,
    .joined_event = joined_event,
    .dropped_event = dropped_event,
};

/* ---- The folder ---- */

static const struct {
    const char *name;
    Resource *database;
} inside_wifi[] = {
    { "known", &wifi_known_database },
    { "nearby", &wifi_nearby_database },
    { "settings", &wifi_settings_database },
};
#define INSIDE (sizeof inside_wifi / sizeof inside_wifi[0])

bool net_wifi_is_there(void)
{
    lock(&net_lock);
    bool there = device != NULL;
    unlock(&net_lock);
    return there;
}

Error net_wifi_list(Names *names)
{
    Error e = OK;

    for (size_t i = 0; i < INSIDE && e == OK; i++)
        e = names_add(names, inside_wifi[i].name, &(Details){ .type = RESOURCE_DATABASE });
    return e;
}

Error net_wifi_open(const char *inside, Resource **resource)
{
    size_t length = strcspn(inside, "/");

    for (size_t i = 0; i < INSIDE; i++) {
        if (strlen(inside_wifi[i].name) != length || memcmp(inside_wifi[i].name, inside, length) != 0)
            continue;
        if (inside[length])
            return ERROR_FILE_NOT_FOLDER;
        *resource = inside_wifi[i].database;
        if (*resource == &wifi_nearby_database)
            net_wifi_want_nearby(true);
        return OK;
    }
    return ERROR_FILE_NOT_FOUND;
}

/* ---- The start ---- */

void net_wifi_settings_ready(void)
{
    start_or_wake();
}

void net_wifi_init(void)
{
    lock_init(&starting);
    events_register(&events.common);
}
