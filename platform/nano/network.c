/* The network, over lwIP. Here are the list of connections, what all kinds share, and the driver's
 * start and stop. lwIP's callbacks, in its own thread, send the events.
 * Full description: doc/internals/nano.md "Network" */
#include <string.h>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "log.h"
#include "lwip/netif.h"
#include "nano.h"
#include "network_internal.h"

Lock network_lock;
unsigned network_messages_lost;

NetworkConnection *network_connections;
Device *network_device;
static unsigned count;
static uint64_t last_number;

void network_enter(void)
{
    LOCK_TCPIP_CORE();
    lock(&network_lock);
}

void network_leave(void)
{
    unlock(&network_lock);
    UNLOCK_TCPIP_CORE();
}

/* ---- The list ---- */

bool network_full(void)
{
    return count == NETWORK_CONNECTIONS;
}

void network_link(NetworkConnection *c)
{
    c->number = ++last_number;
    c->next = network_connections;
    network_connections = c;
    count++;
}

Error network_add(Kind kind, Device *d, void *owner, NetworkConnection **out)
{
    NetworkConnection *c = network_full() ? NULL : mem_alloc(sizeof *c);

    if (!c)
        return ERROR_NO_MEMORY;
    *c = (NetworkConnection){ .kind = kind, .device = d, .owner = owner, .wants_data = true };
    network_link(c);
    *out = c;
    return OK;
}

void network_remove(NetworkConnection *c)
{
    NetworkConnection **at = &network_connections;

    while (*at != c)
        at = &(*at)->next;
    *at = c->next;
    count--;
    mem_free(c);
}

static void drop(NetworkConnection *c, bool reset)
{
    if (c->kind == KIND_UDP)
        network_udp_close(c);
    else if (c->kind != KIND_PING) /* which has nothing of lwIP's */
        network_tcp_close(c, reset);
    network_remove(c);
}

/* ---- Errors and addresses ---- */

Error network_error(err_t reason, const char *call)
{
    switch (reason) {
    case ERR_OK:
        return OK;
    case ERR_MEM:
    case ERR_BUF: /* also: no free port */
        return ERROR_NO_MEMORY;
    case ERR_RTE:
        return ERROR_NETWORK_UNREACHABLE;
    case ERR_USE:
        return ERROR_NETWORK_PORT_IN_USE;
    default:
        log_error("network", "%s: lwIP's error %d", call, reason);
        return ERROR_BAD_REQUEST;
    }
}

ip_addr_t network_to_lwip(const NetworkAddress *a)
{
    ip_addr_t ip = IPADDR4_INIT_BYTES(a->bytes[0], a->bytes[1], a->bytes[2], a->bytes[3]);

    return ip;
}

NetworkAddress network_from_lwip(const ip_addr_t *ip, uint16_t port)
{
    NetworkAddress a = { .port = port };

    memcpy(a.bytes, &ip_2_ip4(ip)->addr, 4); /* already in the network's order */
    return a;
}

Error network_check_here(const NetworkAddress *a)
{
    const ip_addr_t ip = network_to_lwip(a);
    struct netif *netif;

    if (a->v6)
        return ERROR_NOT_SUPPORTED;
    if (ip_addr_isany(&ip) || a->bytes[0] == 127)
        return OK;
    NETIF_FOREACH(netif) {
        if (ip4_addr_eq(netif_ip4_addr(netif), ip_2_ip4(&ip)))
            return OK;
    }
    return ERROR_BAD_REQUEST;
}

/* ---- The calls for all kinds ---- */

static Error close_call(Device *d, NetworkConnection *c)
{
    (void)d;
    network_enter();
    drop(c, false);
    network_leave();
    return OK;
}

static Error local_address(Device *d, NetworkConnection *c, NetworkAddress *out)
{
    (void)d;
    lock(&network_lock);
    *out = c->local;
    unlock(&network_lock);
    return OK;
}

static Error cancel(Device *d, void *owner)
{
    NetworkConnection *next;

    (void)d;
    lock(&network_lock);
    network_names_cancel(owner);
    for (NetworkConnection *c = network_connections; c; c = next) {
        next = c->next;
        if (c->kind == KIND_PING && c->owner == owner)
            network_remove(c);
    }
    unlock(&network_lock);
    return OK;
}

/* ---- Start and stop ---- */

void network_init(void)
{
    lock_init(&network_lock);
}

/* Once per run of the computer: lwIP can't be stopped. */
static Error start_lwip(void)
{
    static bool started;

    if (started)
        return OK;
    esp_err_t e = esp_event_loop_create_default();
    if (e == ESP_OK || e == ESP_ERR_INVALID_STATE) /* it exists already */
        e = esp_netif_init();
    if (e == ESP_OK)
        e = network_interfaces_init();
    if (e != ESP_OK) {
        log_error("network", "cannot start lwIP: %s", esp_err_to_name(e));
        return ERROR_NO_MEMORY;
    }
    started = true;
    return OK;
}

static Error start(void)
{
    Error e = start_lwip();

    if (e != OK)
        return e;
    Device *d = device_add(&network_driver.common, "Nano network", NULL);
    if (!d)
        return ERROR_NO_MEMORY;
    lock(&network_lock);
    network_device = d;
    unlock(&network_lock);
    return OK;
}

static void stop(void)
{
    network_enter();
    network_device = NULL;
    network_names_cancel_all();
    while (network_connections)
        drop(network_connections, true);
    network_leave();
    network_interfaces_forget();
}

static const char *const kind_names[] = {
    [KIND_TCP] = "tcp", [KIND_SERVER] = "server", [KIND_UDP] = "udp", [KIND_PING] = "ping", NULL,
};

static const Value connection_values[] = {
    { "number", VALUE_UNSIGNED64, .offset = offsetof(NetworkConnection, number) },
    { "kind", VALUE_NAMED, .offset = offsetof(NetworkConnection, kind), .names = kind_names },
    { "port", VALUE_UNSIGNED16, .offset = offsetof(NetworkConnection, local.port),
      .help = "this side's" },
    { "connecting", VALUE_BOOL, .offset = offsetof(NetworkConnection, connecting) },
    { "failed", VALUE_BOOL, .offset = offsetof(NetworkConnection, failed) },
    { 0 },
};

static const Value values[] = {
    { "connections", VALUE_LIST, .where = &network_connections,
      .next = offsetof(NetworkConnection, next), .item = connection_values,
      .help = "also servers, UDP ports and pings" },
    { "messages_lost", VALUE_UNSIGNED, &network_messages_lost,
      .help = "UDP messages thrown away because nobody read those before them" },
    { 0 },
};

NetworkDriver network_driver = {
    .common = { .part = { .name = "network", .lock = &network_lock, .values = values },
                .type = "network",
                .start = start,
                .stop = stop },
    .find_address = network_names_find_address,
    .ping = network_ping_send,
    .cancel = cancel,
    .connect = network_tcp_connect,
    .serve = network_tcp_serve,
    .accept = network_tcp_accept,
    .open_udp = network_udp_open,
    .send = network_tcp_send,
    .receive = network_tcp_receive,
    .send_to = network_udp_send_to,
    .receive_from = network_udp_receive_from,
    .end_sending = network_tcp_end_sending,
    .close = close_call,
    .local_address = local_address,
    .set_option = network_tcp_set_option,
    .get_option = network_tcp_get_option,
    .interfaces = network_interfaces_list,
    .set_interface = network_interfaces_set,
    .set_name = network_interfaces_set_name,
};
