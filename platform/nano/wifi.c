/* The driver wifi: searching, joining and leaving networks, with the radio of the ESP32-C6. The
 * module's calls only say what is wanted. The thread wifi makes it so with IDF's esp_wifi, whose calls
 * esp_hosted sends to the C6 and may wait 5 s for an answer, and sends the events. What goes through
 * the network is the driver network's, which gets the interface from here. */
#include "wifi.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "c6.h"
#include "eh_host_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "log.h"
#include "monocypher.h"
#include "network.h"
#include "platform.h"
#include "utilities/queue.h"

#define STACK 8192
#define SECOND_US 1000000ull
#define JOIN_LIMIT_US (29 * SECOND_US)  /* the module was promised an answer in 30 s */
#define END_LIMIT_US (6 * SECOND_US)    /* for the C6 to say that something ended */
#define SCAN_LIMIT_US (30 * SECOND_US)  /* one takes about 3 s, more while a network is joined */
#define SCAN_AGAIN_US (SECOND_US / 2)   /* after one that failed */
#define SEARCH_LATE_US (10 * SECOND_US) /* a search ends without a full round after this */
#define LONGEST_SLEEP_MS (60 * 60 * 1000)
#define NOT_DUE UINT64_MAX
#define EVENTS 16
#define FOUND_MAX 64 /* access points of one scan */
#define WIFI_NAME_SIZE sizeof((WifiNetwork *)0)->name
#define PASSWORD_MIN 8 /* no network with WPA2 has a shorter one */
#define PASSWORD_MAX 64

static Lock wifi_lock; /* covers all below but the queue. Held during our events, never during IDF's calls */
static Device *device; /* NULL until the C6 is ready */
static Thread *thread; /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */
static esp_netif_t *netif; /* only the thread uses it */
static bool library_started; /* the same */

typedef enum { RADIO_WAITING, RADIO_OFF, RADIO_ON, RADIO_STOPPING } Radio;
static Radio radio;    /* what it is */
static bool wanted_on; /* what the module wants it to be */
static bool broken;    /* a restart of the C6 was asked for: the thread only waits for it */
static uint64_t radio_limit_us; /* RADIO_STOPPING */
static char country[3];         /* "": the C6's own choice */

static struct {
    bool running; /* the module waits for its end */
    unsigned number;
    unsigned rounds; /* complete ones */
    uint64_t end_us;
} search;

/* The C6 looks for access points once, for a round of the search. */
typedef enum { SCAN_NONE, SCAN_RUNNING, SCAN_STOPPING } Scan;
static Scan scan;
static unsigned scan_search;     /* the search that it is for */
static uint64_t scan_limit_us;   /* SCAN_RUNNING, SCAN_STOPPING */
static uint64_t scan_again_us;

/* What the module wants. Each join has a number, so that what comes for an older one is recognized. */
static struct {
    unsigned last;   /* number */
    unsigned wanted; /* the number of the network to be in, or 0: none */
    bool running;    /* the module waits for the joined event of `wanted` */
    uint64_t end_us;
    char name[WIFI_NAME_SIZE];
    char password[PASSWORD_MAX + 1]; /* "": none. Wiped once joining ends */
    bool bad_password; /* no network can have it */
} joining;

/* What the C6 does. Each LINK_JOINING ends with exactly one WIFI_EVENT_STA_DISCONNECTED, at the latest
 * when the network is left. */
typedef enum { LINK_NONE, LINK_JOINING, LINK_JOINED, LINK_LEAVING } Link;
static Link link;
static unsigned link_number; /* the join that it is for */
#define NO_JOIN UINT_MAX     /* of a link that nobody asked for */
static uint64_t link_limit_us; /* LINK_LEAVING */

/* For `show wifi` */
static char joined[WIFI_NAME_SIZE]; /* "" while in none */
static int last_signal;
static unsigned channel;

/* ---- What IDF tells, in the thread of its events, which must not wait for wifi_lock: the thread
 * wifi may hold up that one with a call ---- */

typedef struct {
    int32_t what; /* WIFI_EVENT_STA_... */
    unsigned number; /* the channel, the reason, or the scan's status */
} IdfEvent;

static Lock queue_lock; /* covers these; the last one taken, and only for a moment */
static IdfEvent queue_memory[EVENTS];
static Queue queue;
static Thread *receiver;

static void idf_event(void *unused, esp_event_base_t base, int32_t id, void *data)
{
    IdfEvent event = { .what = id };

    (void)unused;
    (void)base;
    if (id == WIFI_EVENT_STA_CONNECTED)
        event.number = ((const wifi_event_sta_connected_t *)data)->channel;
    else if (id == WIFI_EVENT_STA_DISCONNECTED)
        event.number = ((const wifi_event_sta_disconnected_t *)data)->reason;
    else if (id == WIFI_EVENT_SCAN_DONE)
        event.number = ((const wifi_event_sta_scan_done_t *)data)->status;
    lock(&queue_lock);
    bool fits = queue_add(&queue, &event);
    if (receiver)
        thread_wake(receiver);
    unlock(&queue_lock);
    if (!fits) {
        log_error("wifi", "the queue of events is full");
        driver_ask_restart(&c6_driver);
    }
}

static bool next_event(IdfEvent *event)
{
    lock(&queue_lock);
    bool found = queue_take(&queue, event);
    unlock(&queue_lock);
    return found;
}

static void set_receiver(Thread *t)
{
    lock(&queue_lock);
    receiver = t;
    queue_init(&queue, queue_memory, sizeof *queue_memory, EVENTS);
    unlock(&queue_lock);
}

/* One by one: a handler of all events would run before IDF's own, which move the interface. */
static const wifi_event_t followed[] = { WIFI_EVENT_STA_STOP, WIFI_EVENT_STA_CONNECTED,
                                         WIFI_EVENT_STA_DISCONNECTED, WIFI_EVENT_SCAN_DONE };

/* ---- What the thread does. With the lock held; true: something changed, so look again ---- */

/* ESP_FAIL is esp_hosted's error for a C6 that didn't answer. */
static void give_up(void)
{
    broken = true;
    driver_ask_restart(&c6_driver);
}

static bool good(const char *call, esp_err_t e)
{
    if (e == ESP_OK)
        return true;
    log_error("wifi", "%s: %s", call, esp_err_to_name(e));
    return false;
}

/* The C6 has just started, so none of these may fail. Without the lock. */
static bool start_library(void)
{
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t e = ESP_OK;

    netif = esp_netif_create_default_wifi_sta();
    for (size_t i = 0; i < sizeof followed / sizeof *followed && e == ESP_OK; i++)
        e = esp_event_handler_register(WIFI_EVENT, followed[i], idf_event, NULL);
    if (!good("esp_event_handler_register", e) || !good("esp_wifi_init", esp_wifi_init(&config)))
        return false;
    library_started = true;
    /* Or the C6 would keep the passwords in its flash. esp_wifi_set_storage doesn't reach it: in
     * esp_hosted 3.1.0 that one does nothing. */
    if (!good("eh_host_wifi_set_storage", eh_host_wifi_set_storage(WIFI_STORAGE_RAM)) ||
        !good("esp_wifi_set_mode", esp_wifi_set_mode(WIFI_MODE_STA)))
        return false;
    network_interface_set(NETWORK_WIFI, netif);
    return true;
}

static void stop_library(void)
{
    if (broken && library_started) {
        /* Nobody will say that the connection is over. */
        esp_netif_action_disconnected(netif, WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, NULL);
        esp_netif_action_stop(netif, WIFI_EVENT, WIFI_EVENT_STA_STOP, NULL);
    } else if (library_started) {
        good("esp_wifi_deinit", esp_wifi_deinit());
    }
    library_started = false;
    /* Waits for one that is running. Its only error is that it wasn't registered. */
    for (size_t i = 0; i < sizeof followed / sizeof *followed; i++)
        esp_event_handler_unregister(WIFI_EVENT, followed[i], idf_event);
    if (netif) {
        network_interface_set(NETWORK_WIFI, NULL);
        esp_netif_destroy_default_wifi(netif);
        netif = NULL;
    }
}

static bool announce(void)
{
    if (radio != RADIO_WAITING || !c6_ready())
        return false;
    unlock(&wifi_lock);
    bool started = start_library();
    Device *added = started ? device_add(&wifi_driver.common, "ESP32-C6 Wi-Fi", NULL) : NULL;
    lock(&wifi_lock);
    device = added;
    if (added)
        radio = RADIO_OFF;
    else
        give_up();
    return true;
}

/* ---- The radio ---- */

static void turn_on(void)
{
    char code[sizeof country];

    memcpy(code, country, sizeof code);
    unlock(&wifi_lock);
    if (code[0]) /* refused: the C6 stays with the channels that it had */
        good("esp_wifi_set_country_code", esp_wifi_set_country_code(code, false));
    bool started = good("esp_wifi_start", esp_wifi_start()) &&
                   /* asleep between beacons, the radio answers late */
                   good("esp_wifi_set_ps", esp_wifi_set_ps(WIFI_PS_NONE));
    lock(&wifi_lock);
    radio = RADIO_ON;
    if (started)
        log_info("wifi", "radio on");
    else
        give_up();
}

static void turn_off(void)
{
    radio = RADIO_STOPPING;
    radio_limit_us = time_now_us() + END_LIMIT_US;
    unlock(&wifi_lock);
    bool stopped = good("esp_wifi_stop", esp_wifi_stop());
    lock(&wifi_lock);
    if (!stopped)
        give_up();
}

static bool follow_radio(uint64_t now)
{
    if (wanted_on && radio == RADIO_OFF) {
        turn_on();
        return true;
    }
    if (!wanted_on && radio == RADIO_ON && scan == SCAN_NONE) {
        turn_off();
        return true;
    }
    if (radio == RADIO_STOPPING && now >= radio_limit_us) {
        log_error("wifi", "the radio doesn't stop");
        give_up();
        return true;
    }
    return false;
}

static void take_radio_off(void)
{
    if (radio != RADIO_STOPPING)
        return;
    radio = RADIO_OFF;
    link = LINK_NONE;
    channel = 0;
    log_info("wifi", "radio off");
}

/* ---- Searching ---- */

static bool may_scan(void)
{
    /* IDF refuses it while it joins a network. */
    return search.running && ((link == LINK_NONE && !joining.running) ||
                              (link == LINK_JOINED && link_number == joining.wanted));
}

static void start_scan(void)
{
    scan = SCAN_RUNNING;
    scan_search = search.number;
    scan_limit_us = time_now_us() + SCAN_LIMIT_US;
    unlock(&wifi_lock);
    esp_err_t e = esp_wifi_scan_start(NULL, false);
    lock(&wifi_lock);
    if (good("esp_wifi_scan_start", e))
        return;
    scan = SCAN_NONE;
    scan_again_us = time_now_us() + SCAN_AGAIN_US;
    if (e == ESP_FAIL)
        give_up();
}

static void stop_scan(void)
{
    scan = SCAN_STOPPING;
    scan_limit_us = time_now_us() + END_LIMIT_US;
    unlock(&wifi_lock);
    bool stopped = good("esp_wifi_scan_stop", esp_wifi_scan_stop());
    lock(&wifi_lock);
    if (!stopped)
        give_up();
}

static bool follow_scan(uint64_t now)
{
    if (radio != RADIO_ON)
        return false;
    if (scan != SCAN_NONE && now >= scan_limit_us) {
        log_error("wifi", "a scan doesn't end");
        give_up();
        return true;
    }
    if (scan == SCAN_RUNNING && !may_scan()) {
        stop_scan();
        return true;
    }
    if (scan == SCAN_NONE && may_scan() && now >= scan_again_us) {
        start_scan();
        return true;
    }
    return false;
}

static bool end_search(uint64_t now)
{
    if (!search.running || now < search.end_us)
        return false;
    /* The first round has to be complete, for each network to come once. */
    if (search.rounds == 0 && (joining.running || now < search.end_us + SEARCH_LATE_US))
        return false;
    search.running = false;
    wifi_search_ended_event(device);
    return true;
}

/* Has an earlier one the same name? Then that one stands for both, with the strongest signal. */
static bool is_repeated(const wifi_ap_record_t *found, int which)
{
    for (int i = 0; i < which; i++)
        if (strncmp((const char *)found[i].ssid, (const char *)found[which].ssid, WIFI_NAME_SIZE) == 0)
            return true;
    return false;
}

static void report(const wifi_ap_record_t *found, int count)
{
    for (int i = 0; i < count; i++) {
        WifiNetwork network = { .signal = found[i].rssi,
                                .needs_password = found[i].authmode != WIFI_AUTH_OPEN };

        if (!found[i].ssid[0] || is_repeated(found, i)) /* no name: it is hidden */
            continue;
        snprintf(network.name, sizeof network.name, "%.32s", (const char *)found[i].ssid);
        for (int j = i + 1; j < count; j++)
            if (strncmp((const char *)found[j].ssid, (const char *)found[i].ssid, WIFI_NAME_SIZE) == 0 &&
                found[j].rssi > network.signal)
                network.signal = found[j].rssi;
        wifi_nearby_event(device, &network);
    }
}

/* Takes what the C6 found out of its memory. NULL: nothing, or it failed. Without the lock. */
static wifi_ap_record_t *read_found(uint16_t *count, esp_err_t *e)
{
    wifi_ap_record_t *found = NULL;

    *e = esp_wifi_scan_get_ap_num(count);
    if (*e != ESP_OK)
        return NULL;
    if (*count > FOUND_MAX)
        *count = FOUND_MAX;
    if (*count > 0)
        found = mem_alloc(*count * sizeof *found);
    /* The C6 keeps them until they are read or this is called. */
    *e = found ? esp_wifi_scan_get_ap_records(count, found) : esp_wifi_clear_ap_list();
    if (!found || *e != ESP_OK)
        *count = 0;
    return found;
}

static void take_scan_done(unsigned status)
{
    Scan was = scan;
    uint16_t count = 0;
    esp_err_t e;

    if (was == SCAN_NONE)
        return;
    scan = SCAN_NONE;
    unlock(&wifi_lock);
    wifi_ap_record_t *found = read_found(&count, &e);
    lock(&wifi_lock);
    if (e == ESP_FAIL)
        give_up();
    if (e != ESP_OK || status != 0) {
        if (was == SCAN_RUNNING)
            log_error("wifi", "a scan failed: status %u, %s", status, esp_err_to_name(e));
        scan_again_us = time_now_us() + SCAN_AGAIN_US;
    } else if (was == SCAN_RUNNING && search.running && scan_search == search.number) {
        search.rounds++;
        report(found, count);
    }
    if (found)
        mem_free(found);
}

/* ---- Joining and leaving ---- */

static void forget_join(void)
{
    joining.running = false;
    joining.wanted = 0;
    crypto_wipe(joining.password, sizeof joining.password);
    joined[0] = '\0';
}

static void end_joining(Error e)
{
    joining.running = false;
    crypto_wipe(joining.password, sizeof joining.password);
    if (e == OK) {
        snprintf(joined, sizeof joined, "%s", joining.name);
        log_info("wifi", "joined %s", joined);
    } else {
        joining.wanted = 0;
    }
    wifi_joined_event(device, e);
}

static void start_join(void)
{
    wifi_config_t config = { .sta = { .scan_method = WIFI_ALL_CHANNEL_SCAN,
                                      .sort_method = WIFI_CONNECT_AP_BY_SIGNAL,
                                      .sae_pwe_h2e = WPA3_SAE_PWE_BOTH } };
    size_t length = strlen(joining.password);
    unsigned number = joining.wanted;

    config.sta.threshold.authmode = length ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    /* Both may fill their fields, with no zero at the end. */
    memcpy(config.sta.ssid, joining.name, strlen(joining.name));
    memcpy(config.sta.password, joining.password, length);
    link = LINK_JOINING;
    link_number = number;
    unlock(&wifi_lock);
    const char *call = "esp_wifi_set_config";
    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &config);
    crypto_wipe(&config, sizeof config);
    if (e == ESP_OK) {
        call = "esp_wifi_connect";
        e = esp_wifi_connect();
    }
    lock(&wifi_lock);
    if (good(call, e))
        return;
    link = LINK_NONE;
    if (e == ESP_FAIL)
        give_up();
    else if (joining.wanted == number)
        end_joining(e == ESP_ERR_WIFI_PASSWORD ? ERROR_WIFI_WRONG_PASSWORD : ERROR_WIFI_NOT_IN_RANGE);
}

static void leave_link(void)
{
    link = LINK_LEAVING;
    link_limit_us = time_now_us() + END_LIMIT_US;
    unlock(&wifi_lock);
    bool left = good("esp_wifi_disconnect", esp_wifi_disconnect());
    lock(&wifi_lock);
    if (!left)
        give_up();
}

static bool follow_link(uint64_t now)
{
    if (joining.running && now >= joining.end_us) {
        log_error("wifi", "%s didn't answer in time", joining.name);
        end_joining(ERROR_WIFI_NOT_IN_RANGE);
        return true;
    }
    if (radio != RADIO_ON)
        return false;
    if ((link == LINK_JOINING || link == LINK_JOINED) && link_number != joining.wanted) {
        leave_link();
        return true;
    }
    if (link == LINK_LEAVING && now >= link_limit_us) {
        log_error("wifi", "the C6 doesn't leave the network");
        give_up();
        return true;
    }
    if (link != LINK_NONE || !joining.running || scan != SCAN_NONE)
        return false;
    if (joining.bad_password)
        end_joining(ERROR_WIFI_WRONG_PASSWORD);
    else
        start_join();
    return true;
}

static void take_connected(unsigned new_channel)
{
    if (link == LINK_NONE)
        link_number = NO_JOIN; /* follow_link leaves it */
    else if (link != LINK_JOINING)
        return;
    link = LINK_JOINED;
    channel = new_channel;
    if (link_number == joining.wanted && joining.running)
        end_joining(OK);
}

/* The C6 can give the first two also when the signal is too weak (OPEN_QUESTIONS). */
static Error reason_error(unsigned reason)
{
    switch (reason) {
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_MIC_FAILURE:
        return ERROR_WIFI_WRONG_PASSWORD;
    default:
        return ERROR_WIFI_NOT_IN_RANGE;
    }
}

/* The C6 says a little later that it left the network before, and esp_hosted takes that for the end of
 * the new attempt, which goes on. Joining again only makes esp_hosted follow it. */
static void go_on_joining(void)
{
    unlock(&wifi_lock);
    esp_err_t e = esp_wifi_connect();
    lock(&wifi_lock);
    if (!good("esp_wifi_connect, again", e))
        give_up();
}

static void take_disconnected(unsigned reason)
{
    Link was = link;

    if (was == LINK_JOINING && (reason == WIFI_REASON_STA_LEAVING || reason == WIFI_REASON_ASSOC_LEAVE)) {
        go_on_joining();
        return;
    }
    link = LINK_NONE;
    channel = 0;
    if (link_number != joining.wanted || (was != LINK_JOINING && was != LINK_JOINED))
        return; /* we asked for it */
    if (was == LINK_JOINED) {
        log_info("wifi", "lost %s: reason %u", joined, reason);
        forget_join();
        wifi_dropped_event(device);
    } else if (joining.running) {
        log_info("wifi", "%s not joined: reason %u", joining.name, reason);
        end_joining(reason_error(reason));
    }
}

/* ---- The thread ---- */

static bool take_event(void)
{
    IdfEvent event;

    if (!next_event(&event))
        return false;
    if (event.what == WIFI_EVENT_STA_STOP)
        take_radio_off();
    else if (radio != RADIO_ON)
        return true; /* the end of what the radio did */
    else if (event.what == WIFI_EVENT_SCAN_DONE)
        take_scan_done(event.number);
    else if (event.what == WIFI_EVENT_STA_CONNECTED)
        take_connected(event.number);
    else if (event.what == WIFI_EVENT_STA_DISCONNECTED)
        take_disconnected(event.number);
    return true;
}

static uint64_t sooner(uint64_t a, uint64_t b)
{
    return a < b ? a : b;
}

static uint64_t next_due_us(uint64_t now)
{
    uint64_t due_us = NOT_DUE;

    if (broken)
        return NOT_DUE;
    if (radio == RADIO_STOPPING)
        due_us = radio_limit_us;
    if (joining.running)
        due_us = sooner(due_us, joining.end_us);
    if (link == LINK_LEAVING)
        due_us = sooner(due_us, link_limit_us);
    if (scan != SCAN_NONE)
        due_us = sooner(due_us, scan_limit_us);
    else if (radio == RADIO_ON && may_scan())
        due_us = sooner(due_us, scan_again_us);
    if (search.running && now < search.end_us)
        due_us = sooner(due_us, search.end_us);
    else if (search.running && !joining.running)
        due_us = sooner(due_us, search.end_us + SEARCH_LATE_US);
    return due_us;
}

static uint32_t time_to_sleep_ms(void)
{
    uint64_t now = time_now_us();
    uint64_t due_us = next_due_us(now);

    if (due_us == NOT_DUE)
        return FOREVER;
    if (due_us <= now)
        return 0;
    uint64_t ms = (due_us - now) / 1000 + 1;
    return ms < LONGEST_SLEEP_MS ? (uint32_t)ms : LONGEST_SLEEP_MS;
}

static bool do_something(void)
{
    uint64_t now = time_now_us();

    return take_event() || (!stopper && announce()) || follow_link(now) || end_search(now) ||
           follow_scan(now) || follow_radio(now);
}

static void run_wifi(void *unused)
{
    (void)unused;
    set_receiver(thread_self());
    lock(&wifi_lock);
    /* When it has to stop, it turns the radio off first, unless the C6 is silent. */
    while (!stopper || (!broken && (radio == RADIO_ON || radio == RADIO_STOPPING))) {
        if (!broken && do_something())
            continue;
        uint32_t ms = time_to_sleep_ms();
        unlock(&wifi_lock);
        thread_sleep(ms);
        lock(&wifi_lock);
    }
    unlock(&wifi_lock);
    stop_library();
    set_receiver(NULL);
    lock(&wifi_lock);
    thread = NULL;
    thread_wake(stopper);
    unlock(&wifi_lock);
}

/* ---- The calls ---- */

/* With the lock held. */
static void wake(void)
{
    if (thread)
        thread_wake(thread);
}

void wifi_c6_ready(void)
{
    lock(&wifi_lock);
    wake();
    unlock(&wifi_lock);
}

static Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&wifi_lock);
    wanted_on = on;
    if (!on) { /* no event comes after this */
        search.running = false;
        forget_join();
    }
    wake();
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
    bool accepted = !wanted_on && code && is_capital(code[0]) && is_capital(code[1]) && !code[2];
    if (accepted)
        memcpy(country, code, sizeof country);
    unlock(&wifi_lock);
    return accepted ? OK : ERROR_BAD_REQUEST;
}

static Error start_search(Device *d, unsigned seconds)
{
    (void)d;
    lock(&wifi_lock);
    bool accepted = wanted_on && !search.running && seconds > 0;
    if (accepted) {
        search.running = true;
        search.number++;
        search.rounds = 0;
        search.end_us = time_now_us() + seconds * SECOND_US;
        wake();
    }
    unlock(&wifi_lock);
    return accepted ? OK : ERROR_BAD_REQUEST;
}

static Error stop_search(Device *d)
{
    (void)d;
    lock(&wifi_lock);
    bool accepted = wanted_on;
    search.running = false;
    wake();
    unlock(&wifi_lock);
    return accepted ? OK : ERROR_BAD_REQUEST;
}

static Error join(Device *d, const char *name, const char *password)
{
    size_t length = name ? strnlen(name, WIFI_NAME_SIZE) : 0;
    size_t password_length = password ? strnlen(password, PASSWORD_MAX + 1) : 0;

    (void)d;
    lock(&wifi_lock);
    bool accepted = wanted_on && length > 0 && length < WIFI_NAME_SIZE;
    if (accepted) {
        forget_join();
        joining.wanted = ++joining.last;
        joining.running = true;
        joining.end_us = time_now_us() + JOIN_LIMIT_US;
        joining.bad_password =
            password_length > PASSWORD_MAX || (password_length > 0 && password_length < PASSWORD_MIN);
        memcpy(joining.name, name, length + 1);
        if (password_length > 0 && !joining.bad_password)
            memcpy(joining.password, password, password_length + 1);
        wake();
    }
    unlock(&wifi_lock);
    return accepted ? OK : ERROR_BAD_REQUEST;
}

static Error leave(Device *d)
{
    (void)d;
    lock(&wifi_lock);
    bool accepted = wanted_on;
    if (joined[0])
        log_info("wifi", "left %s", joined);
    forget_join();
    wake();
    unlock(&wifi_lock);
    return accepted ? OK : ERROR_BAD_REQUEST;
}

/* The only one that asks the C6 itself. */
static Error read_signal(Device *d, int *signal)
{
    int now = 0;

    (void)d;
    lock(&wifi_lock);
    bool in_network = joined[0] != '\0' && !broken;
    unlock(&wifi_lock);
    if (!in_network)
        return ERROR_BAD_REQUEST;
    esp_err_t e = esp_wifi_sta_get_rssi(&now);
    if (e != ESP_OK && e != ESP_FAIL)
        return ERROR_BAD_REQUEST; /* the network was lost meanwhile */
    lock(&wifi_lock);
    if (e == ESP_OK) {
        *signal = last_signal = now;
    } else {
        good("esp_wifi_sta_get_rssi", e);
        give_up();
    }
    unlock(&wifi_lock);
    return e == ESP_OK ? OK : ERROR_NO_ANSWER;
}

/* ---- Start and stop ---- */

/* The common part removes the device afterwards. */
static void stop(void)
{
    lock(&wifi_lock);
    wanted_on = false;
    search.running = false;
    forget_join();
    stopper = thread_self();
    wake();
    while (thread) {
        unlock(&wifi_lock);
        thread_sleep(FOREVER);
        lock(&wifi_lock);
    }
    stopper = NULL;
    device = NULL;
    radio = RADIO_WAITING;
    link = LINK_NONE;
    scan = SCAN_NONE;
    channel = 0;
    country[0] = '\0';
    unlock(&wifi_lock);
}

/* Doesn't wait for the C6: the device comes when it is ready. */
static Error start(void)
{
    lock(&wifi_lock);
    broken = false;
    thread = thread_create("wifi", run_wifi, NULL, STACK, PRIORITY_HIGH);
    bool created = thread != NULL;
    unlock(&wifi_lock);
    return created ? OK : ERROR_NO_MEMORY;
}

void wifi_init(void)
{
    lock_init(&wifi_lock);
    lock_init(&queue_lock);
    esp_log_level_set("eh_wifi", ESP_LOG_WARN); /* at its normal level it writes each network's name */
}

static const Value values[] = {
    { "on", VALUE_BOOL, &wanted_on, .help = "the radio" },
    { "joined", VALUE_TEXT, joined, .help = "the network" },
    { "searching", VALUE_BOOL, &search.running, .help = "the module waits for its end" },
    { "signal", VALUE_INT, &last_signal, .help = "in dBm, the last time that it was asked for" },
    { "channel", VALUE_UNSIGNED, &channel, .help = "of the network; 0: in none" },
    { 0 },
};

WifiDriver wifi_driver = {
    .common = { .part = { .name = "wifi", .lock = &wifi_lock, .values = values },
                .type = "wifi",
                .uses = &c6_driver,
                .start = start,
                .stop = stop },
    .set_on = set_on,
    .set_country = set_country,
    .search = start_search,
    .stop_search = stop_search,
    .join = join,
    .leave = leave,
    .signal = read_signal,
};
