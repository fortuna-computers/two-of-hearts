/* How fast the driver network is over Wi-Fi. By hand, with test/nano/network-speed.py on the PC: make nano-speed.
 *
 * Serves the protocol of bringup/wifi/main/server.c: lines on port 5000, data on 5001.
 *   TABLE             TABLE <crc>, of the noise that both sides send
 *   RUN <way> <secs>  way: send, receive or both. GO, and the PC opens the data connection. At the end
 *                     DONE <sent> <received> <wrong>
 * and besides:
 *   MEMORY            MEMORY <free> <lowest> <dma>: bytes of internal RAM, now and the least since the start,
 *                     and of those free now, the ones that the C6's link can use
 *   STALL             GO, and the PC opens a data connection, which is never read: STALLED <how many>
 *   RELEASE           closes those: RELEASED
 *   END               ends the test
 * What goes wrong is answered with FAILED <why>. One thread does everything: each event only wakes it. */
#include <inttypes.h>

#include "c6.h"
#include "devices/network.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "nano.h"
#include "network.h"
#include "real-network.h"
#include "test.h"
#include "wifi.h"

#include "../../bringup/wifi/main/table.c"

#define COMMAND_PORT 5000
#define DATA_PORT 5001
#define SECOND_US 1000000u
#define WHOLE_US (300 * SECOND_US)
#define START_US (40 * SECOND_US) /* a join takes at most 30 s */
#define SILENT_US (10 * SECOND_US) /* without a byte, or a visitor: a dead connection */
#define MAX_RUN_S 60
#define MAX_STALLED 3 /* more may leave no internal RAM, and c6 crashes the kernel without it */

static Driver *const list[] = { &network_driver.common, &c6_driver, &wifi_driver.common, NULL };

static Thread *test_thread;
static _Atomic(Device *) network, wifi;
static atomic_int joins, dropped;
static _Atomic(Error) joined_error;
static uint64_t end_us; /* of the whole test */

static uint8_t buffer[TABLE_PIECE];
static NetworkConnection *data_server;
static NetworkConnection *stalled[MAX_STALLED];
static int stalled_count;

/* ---- The module: events ---- */

static void wake(void)
{
    thread_wake(test_thread);
}

static void network_added(Device *d)
{
    atomic_store(&network, d);
    wake();
}

static void network_removed(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    atomic_store(&network, NULL);
}

static void something_event(Device *d, void *owner)
{
    (void)d;
    (void)owner;
    wake();
}

static void failed_event(Device *d, void *owner, Error error)
{
    (void)d;
    (void)owner;
    log_info("test", "a connection failed: %s", error_text(error));
    wake();
}

static void interfaces_changed_event(Device *d)
{
    (void)d;
    wake();
}

static NetworkEvents network_events = {
    .common = { "network", network_added, network_removed },
    .visitor_event = something_event,
    .data_event = something_event,
    .room_event = something_event,
    .failed_event = failed_event,
    .interfaces_changed_event = interfaces_changed_event,
};

static void wifi_added(Device *d)
{
    atomic_store(&wifi, d);
    wake();
}

static void wifi_removed(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    atomic_store(&wifi, NULL);
}

static void joined_event(Device *d, Error error)
{
    (void)d;
    atomic_store(&joined_error, error);
    atomic_fetch_add(&joins, 1);
    wake();
}

static void dropped_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&dropped, 1);
    wake();
}

static WifiEvents wifi_events = {
    .common = { "wifi", wifi_added, wifi_removed },
    .joined_event = joined_event,
    .dropped_event = dropped_event,
};

/* ---- Waiting ---- */

/* Until an event comes. False once the time is over, or the whole test's. */
static bool wait_event(uint64_t limit_us)
{
    uint64_t now_us = time_now_us();

    if (limit_us > end_us)
        limit_us = end_us;
    if (now_us >= limit_us)
        return false;
    thread_sleep((uint32_t)((limit_us - now_us) / 1000 + 1));
    return true;
}

#define WAIT_START(condition)                                        \
    do {                                                             \
        uint64_t limit_ = time_now_us() + START_US;                  \
        while (!(condition) && wait_event(limit_))                   \
            ;                                                        \
        CHECK(condition);                                            \
        if (!(condition))                                            \
            test_end();                                              \
    } while (0)

/* ---- The network ---- */

static NetworkInterface read_wifi(void)
{
    NetworkInterface all[2] = { 0 };
    unsigned count = 0;

    CHECK(network_interfaces(network, all, 2, &count) == OK && count == 2);
    return all[NETWORK_WIFI];
}

static bool has_address(void)
{
    NetworkInterface i = read_wifi();

    return i.connected && (i.address.bytes[0] || i.address.bytes[1]);
}

static void join(void)
{
    WAIT_START(atomic_load(&network) && atomic_load(&wifi));
    CHECK(wifi_set_on(wifi, true) == OK);
    CHECK(wifi_join(wifi, name, password) == OK);
    WAIT_START(atomic_load(&joins) > 0);
    CHECK(atomic_load(&joined_error) == OK);
    WAIT_START(has_address());
}

static NetworkConnection *serve(uint16_t port)
{
    NetworkConnection *server = NULL;

    CHECK(network_serve(network, &(NetworkAddress){ .port = port }, NULL, &server) == OK);
    if (!server)
        test_end();
    return server;
}

/* NULL if nobody comes in time. */
static NetworkConnection *accept_visitor(NetworkConnection *server, uint64_t limit_us)
{
    NetworkConnection *c = NULL;
    NetworkAddress from;
    Error e;

    while ((e = network_accept(network, server, NULL, &c, &from)) == ERROR_NETWORK_TRY_LATER &&
           wait_event(limit_us))
        ;
    if (e != OK)
        log_info("test", "no visitor: %s", error_text(e));
    return c;
}

/* ---- The commands ---- */

/* Also shows it in the log. */
static void answer(NetworkConnection *client, const char *line)
{
    char text[96];
    size_t length = (size_t)snprintf(text, sizeof text, "%s\n", line), sent = 0;

    log_info("test", "%s", line);
    /* So little always fits. */
    CHECK(network_send(network, client, text, length, &sent) == OK && sent == length);
}

static void answer_failed(NetworkConnection *client, const char *what, Error error)
{
    char line[80];

    snprintf(line, sizeof line, "FAILED %s: %s", what, error_text(error));
    answer(client, line);
}

typedef struct {
    uint64_t sent, received, wrong;
} Transfer;

/* Until both sides have ended, or an error. Each round does what can be done now of both. */
static Error transfer(NetworkConnection *data, bool sends, bool receives, int seconds, Transfer *t)
{
    uint64_t send_until_us = time_now_us() + (uint64_t)seconds * SECOND_US;
    uint64_t last_us = time_now_us();

    while (sends || receives) {
        Error sent_error = ERROR_NETWORK_TRY_LATER, got_error = ERROR_NETWORK_TRY_LATER;
        size_t sent = 0, got = 0;

        if (sends && time_now_us() >= send_until_us) {
            sends = false;
            sent_error = network_end_sending(network, data);
        } else if (sends) {
            sent_error = network_send(network, data, table_at(t->sent), TABLE_PIECE, &sent);
            t->sent += sent;
        }
        if (sent_error != OK && sent_error != ERROR_NETWORK_TRY_LATER)
            return sent_error;

        if (receives) {
            got_error = network_receive(network, data, buffer, sizeof buffer, &got);
            t->wrong += table_wrong(t->received, buffer, got);
            t->received += got;
            if (got_error == OK && got == 0)
                receives = false;
        }
        if (got_error != OK && got_error != ERROR_NETWORK_TRY_LATER)
            return got_error;

        if (sent_error == OK || got_error == OK)
            last_us = time_now_us();
        else if (!wait_event(last_us + SILENT_US))
            return ERROR_NETWORK_TRY_LATER;
    }
    return OK;
}

static void run(NetworkConnection *client, const char *way, int seconds)
{
    bool both = strcmp(way, "both") == 0;
    bool sends = both || strcmp(way, "send") == 0, receives = both || strcmp(way, "receive") == 0;
    Transfer t = { 0 };
    char line[80];

    if (!(sends || receives) || seconds < 1 || seconds > MAX_RUN_S) {
        answer(client, "FAILED RUN needs send, receive or both, and 1 to 60 seconds");
        return;
    }
    answer(client, "GO");
    NetworkConnection *data = accept_visitor(data_server, time_now_us() + SILENT_US);
    if (!data) {
        answer(client, "FAILED no data connection came");
        return;
    }
    Error e = transfer(data, sends, receives, seconds, &t);
    CHECK(network_close(network, data) == OK);
    if (e != OK) {
        answer_failed(client, "the data connection", e);
        return;
    }
    snprintf(line, sizeof line, "DONE %" PRIu64 " %" PRIu64 " %" PRIu64, t.sent, t.received, t.wrong);
    answer(client, line);
}

static void stall(NetworkConnection *client)
{
    char line[32];

    if (stalled_count == MAX_STALLED) {
        answer(client, "FAILED too many");
        return;
    }
    answer(client, "GO");
    NetworkConnection *data = accept_visitor(data_server, time_now_us() + SILENT_US);
    if (!data) {
        answer(client, "FAILED no data connection came");
        return;
    }
    stalled[stalled_count++] = data;
    snprintf(line, sizeof line, "STALLED %d", stalled_count);
    answer(client, line);
}

static void release(void)
{
    while (stalled_count > 0)
        CHECK(network_close(network, stalled[--stalled_count]) == OK);
}

/* False for the one that ends the test. */
static bool obey(NetworkConnection *client, const char *line)
{
    char way[8], text[64];
    int seconds;

    if (strcmp(line, "TABLE") == 0) {
        snprintf(text, sizeof text, "TABLE %08" PRIx32, table_crc());
        answer(client, text);
    } else if (sscanf(line, "RUN %7s %d", way, &seconds) == 2) {
        run(client, way, seconds);
    } else if (strcmp(line, "MEMORY") == 0) {
        multi_heap_info_t heap, dma;
        heap_caps_get_info(&heap, MALLOC_CAP_INTERNAL);
        heap_caps_get_info(&dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        snprintf(text, sizeof text, "MEMORY %zu %zu %zu", heap.total_free_bytes, heap.minimum_free_bytes,
                 dma.total_free_bytes);
        answer(client, text);
    } else if (strcmp(line, "STALL") == 0) {
        stall(client);
    } else if (strcmp(line, "RELEASE") == 0) {
        release();
        answer(client, "RELEASED");
    } else if (strcmp(line, "END") == 0) {
        return false;
    } else {
        answer(client, "FAILED unknown command");
    }
    return true;
}

/* Until the PC ends the connection (true) or the test (false). */
static bool obey_all(NetworkConnection *client)
{
    char line[64];
    size_t length = 0;

    for (;;) {
        char c;
        size_t got;
        Error e = network_receive(network, client, &c, 1, &got);

        if (e == ERROR_NETWORK_TRY_LATER && wait_event(end_us))
            continue;
        if (e != OK || got == 0)
            return true;
        if (c == '\n') {
            line[length] = '\0';
            length = 0;
            if (!obey(client, line))
                return false;
        } else if (length < sizeof line - 1) {
            line[length++] = c;
        } else {
            answer(client, "FAILED the line is too long");
            return true;
        }
    }
}

void kernel_main(void)
{
    if (!read_network()) {
        log_info("test", "there is no bringup/wifi/network.txt");
        CHECK(!"the network is known");
        test_end();
    }
    end_us = time_now_us() + WHOLE_US;
    test_thread = thread_self();
    events_register(&network_events.common);
    events_register(&wifi_events.common);
    drivers_start(list);
    join();
    if (!table_make()) {
        CHECK(!"there is memory for the table");
        test_end();
    }

    NetworkConnection *commands = serve(COMMAND_PORT);
    data_server = serve(DATA_PORT);
    const uint8_t *a = read_wifi().address.bytes;
    log_info("test", "ADDRESS %u.%u.%u.%u", a[0], a[1], a[2], a[3]);

    bool ended = false;
    NetworkConnection *client;
    while (!ended && (client = accept_visitor(commands, end_us))) {
        ended = !obey_all(client);
        CHECK(network_close(network, client) == OK);
    }
    CHECK(ended); /* or 5 minutes have passed */
    CHECK(atomic_load(&dropped) == 0);
    release();
    network_close(network, commands);
    network_close(network, data_server);
    drivers_stop();
    test_end();
}
