/* The headers of network, Wi-Fi and Bluetooth, with a fake driver and module. */
#include "devices.h"

#include <inttypes.h>

#include "devices/bluetooth.h"
#include "devices/network.h"
#include "devices/wifi.h"
#include "kernel.h"

/* ---- Network ---- */

struct NetworkConnection {
    int number;
};

static NetworkConnection seven = { 7 };
static const NetworkAddress address = { .bytes = { 10, 0, 0, 1 }, .port = 80 };
static int owner;

#define MINE(p) ((p) == &owner)

static Error find_address(Device *d, const char *name, void *o)
{
    (void)d;
    NOTE("find_address %s %d", name, MINE(o));
    return OK;
}

static Error find_name(Device *d, const NetworkAddress *a, void *o)
{
    (void)d;
    NOTE("find_name %u %d", a->bytes[0], MINE(o));
    return OK;
}

static Error ping(Device *d, const NetworkAddress *to, unsigned size, void *o)
{
    (void)d;
    NOTE("ping %u %u %d", to->bytes[3], size, MINE(o));
    return OK;
}

static Error cancel(Device *d, void *o)
{
    (void)d;
    NOTE("cancel %d", MINE(o));
    return OK;
}

static Error connect(Device *d, const NetworkAddress *from, const NetworkAddress *to, void *o,
                     NetworkConnection **out)
{
    (void)d;
    NOTE("connect %u %u %d", from ? from->port : 0, to->port, MINE(o));
    *out = &seven;
    return OK;
}

static Error serve(Device *d, const NetworkAddress *at, void *o, NetworkConnection **out)
{
    (void)d;
    (void)out;
    NOTE("serve %u %u %d", at->bytes[0], at->port, MINE(o));
    return ERROR_NETWORK_PORT_IN_USE;
}

static Error accept(Device *d, NetworkConnection *server, void *o, NetworkConnection **out,
                    NetworkAddress *from)
{
    (void)d;
    NOTE("accept %d %d", server->number, MINE(o));
    *out = &seven;
    *from = address;
    return OK;
}

static Error open_udp(Device *d, const NetworkAddress *at, void *o, NetworkConnection **out)
{
    (void)d;
    NOTE("open_udp %u %u %d", at->bytes[0], at->port, MINE(o));
    *out = &seven;
    return OK;
}

static Error send(Device *d, NetworkConnection *c, const void *from, size_t size, size_t *sent)
{
    (void)d;
    NOTE("send %d %.*s", c->number, (int)size, (const char *)from);
    *sent = size - 1;
    return OK;
}

static Error receive(Device *d, NetworkConnection *c, void *to, size_t size, size_t *got)
{
    (void)d;
    (void)to;
    (void)got;
    NOTE("receive %d %zu", c->number, size);
    return ERROR_NETWORK_TRY_LATER;
}

static Error send_to(Device *d, NetworkConnection *c, const NetworkAddress *to, const void *from,
                     size_t size)
{
    (void)d;
    NOTE("send_to %d %u %.*s", c->number, to->port, (int)size, (const char *)from);
    return OK;
}

static Error receive_from(Device *d, NetworkConnection *c, NetworkAddress *from, void *to,
                          size_t size, size_t *got)
{
    (void)d;
    (void)to;
    NOTE("receive_from %d %zu", c->number, size);
    *from = address;
    *got = 100;
    return OK;
}

static Error end_sending(Device *d, NetworkConnection *c)
{
    (void)d;
    NOTE("end_sending %d", c->number);
    return OK;
}

static Error close(Device *d, NetworkConnection *c)
{
    (void)d;
    NOTE("close %d", c->number);
    return OK;
}

static Error local_address(Device *d, NetworkConnection *c, NetworkAddress *out)
{
    (void)d;
    NOTE("local_address %d", c->number);
    *out = address;
    return OK;
}

static Error set_option(Device *d, NetworkConnection *c, NetworkOption option, int value)
{
    (void)d;
    NOTE("set_option %d %d %d", c->number, option, value);
    return OK;
}

static Error get_option(Device *d, NetworkConnection *c, NetworkOption option, int *value)
{
    (void)d;
    NOTE("get_option %d %d", c->number, option);
    *value = 1;
    return OK;
}

static Error interfaces(Device *d, NetworkInterface *list, unsigned size, unsigned *count)
{
    (void)d;
    NOTE("interfaces %u", size);
    list[0] = (NetworkInterface){ .name = "wifi", .prefix = 24 };
    *count = 2;
    return OK;
}

static Error set_interface(Device *d, const NetworkInterface *interface)
{
    (void)d;
    NOTE("set_interface %s %d", interface->name, interface->automatic);
    return OK;
}

static Error set_name(Device *d, const char *name)
{
    (void)d;
    NOTE("set_name %s", name);
    return OK;
}

static NetworkDriver network = {
    .common = { .part = { .name = "network" }, .type = "network" },
    .find_address = find_address,
    .find_name = find_name,
    .ping = ping,
    .cancel = cancel,
    .connect = connect,
    .serve = serve,
    .accept = accept,
    .open_udp = open_udp,
    .send = send,
    .receive = receive,
    .send_to = send_to,
    .receive_from = receive_from,
    .end_sending = end_sending,
    .close = close,
    .local_address = local_address,
    .set_option = set_option,
    .get_option = get_option,
    .interfaces = interfaces,
    .set_interface = set_interface,
    .set_name = set_name,
};
static NetworkDriver simple_network = {
    .common = { .part = { .name = "simple" }, .type = "network" },
};

static void address_found_event(Device *d, void *o, Error e, const NetworkAddress *list,
                                unsigned count)
{
    NOTE("address_found %s %d %d %u %u", d->name, MINE(o), e == OK, list[0].bytes[0], count);
}
static void name_found_event(Device *d, void *o, Error e, const char *name)
{
    NOTE("name_found %s %d %d %s", d->name, MINE(o), e == ERROR_NETWORK_NOT_FOUND,
         name ? name : "none");
}
static void ping_event(Device *d, void *o, Error e, uint32_t microseconds)
{
    NOTE("ping %s %d %d %" PRIu32, d->name, MINE(o), e == OK, microseconds);
}
static void connected_event(Device *d, void *o) { NOTE("connected %s %d", d->name, MINE(o)); }
static void visitor_event(Device *d, void *o) { NOTE("visitor %s %d", d->name, MINE(o)); }
static void data_event(Device *d, void *o) { NOTE("data %s %d", d->name, MINE(o)); }
static void room_event(Device *d, void *o) { NOTE("room %s %d", d->name, MINE(o)); }
static void failed_event(Device *d, void *o, Error e)
{
    NOTE("failed %s %d %d", d->name, MINE(o), e == ERROR_NETWORK_REFUSED);
}
static void interfaces_changed_event(Device *d) { NOTE("interfaces_changed %s", d->name); }

static NetworkEvents network_events = {
    .common = { .type = "network" },
    .address_found_event = address_found_event,
    .name_found_event = name_found_event,
    .ping_event = ping_event,
    .connected_event = connected_event,
    .visitor_event = visitor_event,
    .data_event = data_event,
    .room_event = room_event,
    .failed_event = failed_event,
    .interfaces_changed_event = interfaces_changed_event,
};

static void test_network_calls(void)
{
    Device device = { .driver = &network.common }, *d = &device;
    Device simple = { .driver = &simple_network.common };
    NetworkConnection *c = NULL;
    NetworkAddress from = { 0 };
    const NetworkAddress here = { .bytes = { 127, 0, 0, 1 }, .port = 8080 };
    NetworkInterface interface;
    unsigned count;
    size_t size = 0;
    char buf[8];
    int value = 0;

    CALLS(network_find_address(d, "example.com", &owner), OK, "find_address example.com 1");
    CALLS(network_find_name(d, &address, &owner), OK, "find_name 10 1");
    CALLS(network_find_name(&simple, &address, &owner), ERROR_NOT_SUPPORTED, "");
    CALLS(network_ping(d, &address, 56, &owner), OK, "ping 1 56 1");
    CALLS(network_cancel(d, &owner), OK, "cancel 1");
    CALLS(network_connect(d, NULL, &address, &owner, &c), OK, "connect 0 80 1");
    CALLS(network_connect(d, &here, &address, &owner, &c), OK, "connect 8080 80 1");
    CHECK(c == &seven);
    CALLS(network_serve(d, &here, &owner, &c), ERROR_NETWORK_PORT_IN_USE, "serve 127 8080 1");
    CALLS(network_accept(d, c, &owner, &c, &from), OK, "accept 7 1");
    CHECK(from.port == 80);
    CALLS(network_open_udp(d, &here, &owner, &c), OK, "open_udp 127 8080 1");
    CALLS(network_send(d, c, "hello", 5, &size), OK, "send 7 hello");
    CHECK(size == 4);
    CALLS(network_receive(d, c, buf, 8, &size), ERROR_NETWORK_TRY_LATER, "receive 7 8");
    CALLS(network_send_to(d, c, &address, "hello", 4), OK, "send_to 7 80 hell");
    CALLS(network_receive_from(d, c, &from, buf, 8, &size), OK, "receive_from 7 8");
    CHECK(size == 100);
    CALLS(network_end_sending(d, c), OK, "end_sending 7");
    CALLS(network_local_address(d, c, &from), OK, "local_address 7");
    CALLS(network_set_option(d, c, NETWORK_NO_DELAY, 1), OK, "set_option 7 1 1");
    CALLS(network_get_option(d, c, NETWORK_KEEPALIVE, &value), OK, "get_option 7 0");
    CHECK(value == 1);
    CALLS(network_close(d, c), OK, "close 7");
    CALLS(network_interfaces(d, &interface, 1, &count), OK, "interfaces 1");
    CHECK(count == 2 && strcmp(interface.name, "wifi") == 0);
    interface.automatic = true;
    CALLS(network_set_interface(d, &interface), OK, "set_interface wifi 1");
    CALLS(network_set_name(d, "Two-of-hearts2"), OK, "set_name Two-of-hearts2");
    CALLS(network_set_name(d, "two_of_hearts"), ERROR_BAD_REQUEST, "");
    CALLS(network_set_name(&simple, "two"), ERROR_NOT_SUPPORTED, "");
}

static void test_names(void)
{
    static const char most[] = "a23456789-b23456789-c23456789-d23456789-e23456789-f23456789-g23";
    char more[sizeof most + 1];

    snprintf(more, sizeof more, "%s4", most);
    CHECK(strlen(most) == 63 && network_name_is_right(most) && !network_name_is_right(more));
    CHECK(network_name_is_right("a") && network_name_is_right("7") && network_name_is_right("A--b"));
    CHECK(!network_name_is_right("") && !network_name_is_right("-") && !network_name_is_right("a-"));
    CHECK(!network_name_is_right("-a") && !network_name_is_right("a.b") && !network_name_is_right("a b"));
    CHECK(!network_name_is_right("a_b") && !network_name_is_right("cora\u00e7\u00e3o"));
}

static void test_network_events(void)
{
    Device device = { .driver = &network.common, .name = "A" }, *d = &device;

    NOTES(network_address_found_event(d, &owner, OK, &address, 1), "");
    NOTES(network_name_found_event(d, &owner, OK, "x"), "");
    NOTES(network_ping_event(d, &owner, OK, 1), "");
    NOTES(network_connected_event(d, &owner), "");
    NOTES(network_visitor_event(d, &owner), "");
    NOTES(network_data_event(d, &owner), "");
    NOTES(network_room_event(d, &owner), "");
    NOTES(network_failed_event(d, &owner, OK), "");
    NOTES(network_interfaces_changed_event(d), "");
    events_register(&network_events.common);
    NOTES(network_address_found_event(d, &owner, OK, &address, 1), "address_found A 1 1 10 1");
    NOTES(network_name_found_event(d, &owner, ERROR_NETWORK_NOT_FOUND, NULL),
          "name_found A 1 1 none");
    NOTES(network_ping_event(d, &owner, OK, 1500), "ping A 1 1 1500");
    NOTES(network_connected_event(d, &owner), "connected A 1");
    NOTES(network_visitor_event(d, &owner), "visitor A 1");
    NOTES(network_data_event(d, &owner), "data A 1");
    NOTES(network_room_event(d, &owner), "room A 1");
    NOTES(network_failed_event(d, &owner, ERROR_NETWORK_REFUSED), "failed A 1 1");
    NOTES(network_interfaces_changed_event(d), "interfaces_changed A");
}

/* ---- Wi-Fi and Bluetooth: these fakes serve both where the shape is the same ---- */

static Error set_on(Device *d, bool on)
{
    NOTE("set_on %s %d", d->name, on);
    return OK;
}

static Error search(Device *d, unsigned seconds)
{
    NOTE("search %s %u", d->name, seconds);
    return OK;
}

static Error stop_search(Device *d)
{
    NOTE("stop_search %s", d->name);
    return OK;
}

static Error set_country(Device *d, const char *code)
{
    (void)d;
    NOTE("set_country %s", code);
    return ERROR_BAD_REQUEST;
}

static Error join(Device *d, const char *name, const char *password)
{
    (void)d;
    NOTE("join %s %s", name, password ? password : "none");
    return OK;
}

static Error leave(Device *d)
{
    (void)d;
    NOTE("leave");
    return OK;
}

static Error get_signal(Device *d, int *signal)
{
    (void)d;
    NOTE("signal");
    *signal = -60;
    return OK;
}

static WifiDriver wifi = {
    .common = { .part = { .name = "wifi" }, .type = "wifi" },
    .set_on = set_on,
    .set_country = set_country,
    .search = search,
    .stop_search = stop_search,
    .join = join,
    .leave = leave,
    .signal = get_signal,
};

static void search_ended_event(Device *d) { NOTE("search_ended %s", d->name); }
static void dropped_event(Device *d) { NOTE("dropped %s", d->name); }
static void joined_event(Device *d, Error e)
{
    NOTE("joined %s %d", d->name, e == ERROR_WIFI_WRONG_PASSWORD);
}
static void network_nearby_event(Device *d, const WifiNetwork *n)
{
    NOTE("nearby %s %s %d %d", d->name, n->name, n->signal, n->needs_password);
}

static WifiEvents wifi_events = {
    .common = { .type = "wifi" },
    .nearby_event = network_nearby_event,
    .search_ended_event = search_ended_event,
    .joined_event = joined_event,
    .dropped_event = dropped_event,
};

static void test_wifi(void)
{
    Device device = { .driver = &wifi.common, .name = "W" }, *d = &device;
    WifiNetwork home = { "home", -40, true };
    int signal = 0;

    CALLS(wifi_set_on(d, true), OK, "set_on W 1");
    CALLS(wifi_set_country(d, "BR"), ERROR_BAD_REQUEST, "set_country BR");
    CALLS(wifi_search(d, 5), OK, "search W 5");
    CALLS(wifi_stop_search(d), OK, "stop_search W");
    CALLS(wifi_join(d, "home", "secret"), OK, "join home secret");
    CALLS(wifi_join(d, "cafe", NULL), OK, "join cafe none");
    CALLS(wifi_leave(d), OK, "leave");
    CALLS(wifi_signal(d, &signal), OK, "signal");
    CHECK(signal == -60);

    NOTES(wifi_nearby_event(d, &home), "");
    NOTES(wifi_search_ended_event(d), "");
    NOTES(wifi_joined_event(d, OK), "");
    NOTES(wifi_dropped_event(d), "");
    events_register(&wifi_events.common);
    NOTES(wifi_nearby_event(d, &home), "nearby W home -40 1");
    NOTES(wifi_search_ended_event(d), "search_ended W");
    NOTES(wifi_joined_event(d, ERROR_WIFI_WRONG_PASSWORD), "joined W 1");
    NOTES(wifi_dropped_event(d), "dropped W");
}

static Error set_paired(Device *d, const BluetoothPairing *list, unsigned count)
{
    (void)d;
    NOTE("set_paired %s %u", list[0].peer.name, count);
    return OK;
}

static Error pair(Device *d, const BluetoothAddress *a, bool number_required)
{
    (void)d;
    NOTE("pair %u %d %d", a->bytes[5], a->random, number_required);
    return OK;
}

static Error stop_pairing(Device *d)
{
    (void)d;
    NOTE("stop_pairing");
    return OK;
}

static BluetoothDriver bluetooth = {
    .common = { .part = { .name = "bt" }, .type = "bluetooth" },
    .set_on = set_on,
    .set_paired = set_paired,
    .search = search,
    .stop_search = stop_search,
    .pair = pair,
    .stop_pairing = stop_pairing,
};

static void peer_nearby_event(Device *d, const BluetoothPeer *p)
{
    NOTE("nearby %s %s %d %d", d->name, p->name, p->kind == BLUETOOTH_KEYBOARD, p->signal);
}
static void type_number_event(Device *d, uint32_t number)
{
    NOTE("type_number %s %06" PRIu32, d->name, number);
}
static void paired_event(Device *d, Error e, const BluetoothPairing *p)
{
    NOTE("paired %s %d %u", d->name, e == OK, p ? p->keys_size : 0);
}

static BluetoothEvents bluetooth_events = {
    .common = { .type = "bluetooth" },
    .nearby_event = peer_nearby_event,
    .search_ended_event = search_ended_event,
    .type_number_event = type_number_event,
    .paired_event = paired_event,
};

static void test_bluetooth(void)
{
    static const BluetoothPairing rii = {
        .peer = { { { 1, 2, 3, 4, 5, 6 }, true }, "Rii RK302", BLUETOOTH_KEYBOARD, -60 },
        .keys_size = 90,
    };
    Device device = { .driver = &bluetooth.common, .name = "B" }, *d = &device;

    CALLS(bluetooth_set_on(d, false), OK, "set_on B 0");
    CALLS(bluetooth_set_paired(d, &rii, 1), OK, "set_paired Rii RK302 1");
    CALLS(bluetooth_search(d, 10), OK, "search B 10");
    CALLS(bluetooth_stop_search(d), OK, "stop_search B");
    CALLS(bluetooth_pair(d, &rii.peer.address, true), OK, "pair 6 1 1");
    CALLS(bluetooth_pair(d, &rii.peer.address, false), OK, "pair 6 1 0");
    CALLS(bluetooth_stop_pairing(d), OK, "stop_pairing");

    NOTES(bluetooth_nearby_event(d, &rii.peer), "");
    NOTES(bluetooth_search_ended_event(d), "");
    NOTES(bluetooth_type_number_event(d, 1), "");
    NOTES(bluetooth_paired_event(d, OK, &rii), "");
    events_register(&bluetooth_events.common);
    NOTES(bluetooth_nearby_event(d, &rii.peer), "nearby B Rii RK302 1 -60");
    NOTES(bluetooth_search_ended_event(d), "search_ended B");
    NOTES(bluetooth_type_number_event(d, 1234), "type_number B 001234");
    NOTES(bluetooth_paired_event(d, OK, &rii), "paired B 1 90");
    NOTES(bluetooth_paired_event(d, ERROR_BLUETOOTH_NOT_PAIRED, NULL), "paired B 0 0");
}

void kernel_main(void)
{
    test_network_calls();
    test_names();
    test_network_events();
    test_wifi();
    test_bluetooth();
    test_end();
}
