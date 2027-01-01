/* The network's interfaces on the Nano, with two that throw away all that is sent: what is told of
 * them, the computer's name, fixed addresses, which one is used, and what breaks when one goes down. */
#include "network.h"

#include <string.h>

#include "esp_netif_net_stack.h"
#include "lwip/dns.h"
#include "lwip/tcpip.h"
#include "network-common.h"
#include "test.h"

#define SEARCHES 4

static Driver **only_network;
static esp_netif_t *netifs[2];

/* ---- The interfaces: only their own driver would be different ---- */

static const char *_Atomic wanted_name; /* what the questions for an address are looked at for */
static atomic_int names_told;

/* All is thrown away, but for a look for the name, which DHCP sends as option 12, its length and its letters. */
static esp_err_t transmit(void *handle, void *data, size_t size)
{
    const char *name = atomic_load(&wanted_name), *bytes = data;
    size_t length = name ? strlen(name) : 0;

    (void)handle;
    for (size_t at = 0; name && at + 2 + length <= size; at++)
        if (bytes[at] == 12 && (size_t)bytes[at + 1] == length && memcmp(bytes + at + 2, name, length) == 0) {
            atomic_fetch_add(&names_told, 1);
            break;
        }
    return ESP_OK;
}

static void free_received(void *handle, void *buffer)
{
    (void)handle;
    (void)buffer;
}

static void make(NetworkInterfaceNumber which)
{
    static int handle; /* any, but not NULL */
    const bool wifi = which == NETWORK_WIFI;
    const esp_netif_inherent_config_t base = {
        .flags = ESP_NETIF_DHCP_CLIENT | ESP_NETIF_FLAG_EVENT_IP_MODIFIED,
        .get_ip_event = wifi ? IP_EVENT_STA_GOT_IP : IP_EVENT_ETH_GOT_IP,
        .lost_ip_event = wifi ? IP_EVENT_STA_LOST_IP : IP_EVENT_ETH_LOST_IP,
        .if_key = wifi ? "TEST_WIFI" : "TEST_ETHERNET",
        .if_desc = "test",
        .route_prio = wifi ? 100 : 50, /* IDF's own */
    };
    const esp_netif_driver_ifconfig_t driver = { .handle = &handle, .transmit = transmit,
                                                 .driver_free_rx_buffer = free_received };
    const esp_netif_config_t config = { .base = &base, .driver = &driver,
                                        .stack = ESP_NETIF_NETSTACK_DEFAULT_ETH };

    netifs[which] = esp_netif_new(&config);
    if (!netifs[which]) {
        CHECK(!"the interface was made");
        test_end();
    }
    esp_netif_action_start(netifs[which], NULL, 0, NULL);
    network_interface_set(which, netifs[which]);
}

static void drop(NetworkInterfaceNumber which)
{
    network_interface_set(which, NULL);
    esp_netif_destroy(netifs[which]);
}

static bool is_connected(NetworkInterfaceNumber which)
{
    return read_interface(which).connected;
}

/* What Wi-Fi or a cable does, until the event. */
static void connect_it(NetworkInterfaceNumber which, bool on)
{
    int seen = count(&interfaces_changed);

    if (on)
        esp_netif_action_connected(netifs[which], NULL, 0, NULL);
    else
        esp_netif_action_disconnected(netifs[which], NULL, 0, NULL);
    wait_past(&interfaces_changed, seen);
    CHECK(is_connected(which) == on);
}

/* 10.9.<net>.1, its gateway .254 and name server .53. */
static NetworkAddress address(uint8_t net, uint8_t last)
{
    return (NetworkAddress){ .bytes = { 10, 9, net, last } };
}

static void fix(const char *name, uint8_t net)
{
    NetworkInterface wanted = { .prefix = 24, .address = address(net, 1),
                                .gateway = address(net, 254), .name_server = address(net, 53) };
    int seen = count(&interfaces_changed);

    strcpy(wanted.name, name);
    CHECK(network_set_interface(current, &wanted) == OK);
    wait_past(&interfaces_changed, seen);
}

/* What lwIP itself has. */
static bool has_address(NetworkInterfaceNumber which, uint8_t net)
{
    esp_netif_ip_info_t info = { 0 };
    const NetworkAddress wanted = address(net, 1);

    CHECK(esp_netif_get_ip_info(netifs[which], &info) == ESP_OK);
    return memcmp(&info.ip.addr, wanted.bytes, 4) == 0 && info.netmask.addr == 0x00ffffff;
}

static bool name_server_is(uint8_t net)
{
    const NetworkAddress wanted = address(net, 53);

    LOCK_TCPIP_CORE();
    ip_addr_t now = *dns_getserver(0);
    UNLOCK_TCPIP_CORE();
    return memcmp(&ip_2_ip4(&now)->addr, wanted.bytes, 4) == 0;
}

/* A connection to this address, where nobody answers. Returns it, with the third number of this
 * side's address in `net`. */
static NetworkConnection *try_connect(NetworkAddress to, Events *owner, uint8_t *net)
{
    NetworkConnection *c = NULL;
    NetworkAddress own = { 0 };

    to.port = 80;
    CHECK(network_connect(current, NULL, &to, owner, &c) == OK);
    if (!c)
        test_end();
    CHECK(network_local_address(current, c, &own) == OK && own.bytes[0] == 10);
    *net = own.bytes[2];
    return c;
}

static void breaks(NetworkConnection *c, Events *owner)
{
    if (wait_past(&owner->failed, 0))
        CHECK(owner->error == ERROR_NETWORK_UNREACHABLE); /* it was still connecting */
    close_it(c, owner);
}

/* ---- The tests, each going on from the one before ---- */

static void test_nothing_connected(void)
{
    static Events o;
    const NetworkAddress to = { .bytes = { 192, 0, 2, 1 } };

    CHECK(!is_connected(NETWORK_WIFI) && !is_connected(NETWORK_ETHERNET));
    CHECK(network_ping(current, &to, 8, &o) == ERROR_NETWORK_UNREACHABLE);
    CHECK(find("name.invalid", &o) == ERROR_NETWORK_UNREACHABLE);
}

static bool is_named(NetworkInterfaceNumber which, const char *expected)
{
    const char *name = NULL;

    CHECK(esp_netif_get_hostname(netifs[which], &name) == ESP_OK);
    return name && strcmp(name, expected) == 0;
}

static void wait_told(const char *name)
{
    atomic_store(&names_told, 0);
    atomic_store(&wanted_name, name);
    WAIT_SOON(atomic_load(&names_told) > 0);
    CHECK(atomic_load(&names_told) > 0);
    atomic_store(&wanted_name, NULL);
}

#define LONGEST "a-name-of-thirty-two-letters-abc"

/* Given before there is any interface, and while there is one. */
static void test_name(void)
{
    CHECK(network_set_name(current, "two-of-hearts") == OK);
    make(NETWORK_WIFI);
    CHECK(is_named(NETWORK_WIFI, "two-of-hearts"));
    CHECK(network_set_name(current, LONGEST) == OK && is_named(NETWORK_WIFI, LONGEST));
    CHECK(network_set_name(current, LONGEST "d") == ERROR_BAD_REQUEST && is_named(NETWORK_WIFI, LONGEST));
    CHECK(network_set_name(current, "hearts") == OK);
}

static void test_wifi(void)
{
    CHECK(!is_connected(NETWORK_WIFI));
    connect_it(NETWORK_WIFI, true); /* DHCP asks, and nobody answers */
    wait_told("hearts");            /* it asks again and again */
    NetworkInterface wifi = read_interface(NETWORK_WIFI);
    CHECK(wifi.automatic && is_zero(&wifi.address) && is_zero(&wifi.name_server));

    fix("wifi", 1);
    wifi = read_interface(NETWORK_WIFI);
    CHECK(wifi.connected && !wifi.automatic && wifi.address.bytes[2] == 1 && wifi.prefix == 24);
    CHECK(has_address(NETWORK_WIFI, 1) && name_server_is(1));
}

/* Nobody answers these searches and this ping. The searches go on in lwIP: test_place_again. */
static void test_no_answer(void)
{
    static Events searches[SEARCHES], extra, ping;
    static const char *const names[SEARCHES] = { "a.invalid", "b.invalid", "c.invalid",
                                                 "d.invalid" };
    const NetworkAddress to = address(1, 2);

    for (int i = 0; i < SEARCHES; i++)
        CHECK(network_find_address(current, names[i], &searches[i]) == OK);
    CHECK(network_find_address(current, "localhost", &extra) == ERROR_NO_MEMORY);
    CHECK(network_ping(current, &to, 8, &ping) == OK);
    thread_sleep(50);
    for (int i = 0; i < SEARCHES; i++) {
        CHECK(count(&searches[i].found) == 0 && network_cancel(current, &searches[i]) == OK);
        forget(&searches[i]);
    }
    CHECK(network_cancel(current, &ping) == OK);
    forget(&ping);
}

static void test_both(void)
{
    static Events far, near, new_one, changed;
    const NetworkAddress outside = { .bytes = { 192, 0, 2, 1 } };
    NetworkConnection *over_wifi, *over_ethernet, *c;
    uint8_t net;

    over_wifi = try_connect(outside, &far, &net);
    CHECK(net == 1);

    /* Ethernet is used from now on; what is open stays. */
    fix("ethernet", 2);
    make(NETWORK_ETHERNET);
    connect_it(NETWORK_ETHERNET, true);
    CHECK(has_address(NETWORK_ETHERNET, 2) && name_server_is(2));
    CHECK(count(&far.failed) == 0);
    over_ethernet = try_connect(outside, &near, &net);
    CHECK(net == 2);

    /* Another address for Wi-Fi breaks what it carried, and changes nothing for Ethernet. */
    fix("wifi", 3);
    breaks(over_wifi, &far);
    CHECK(has_address(NETWORK_WIFI, 3) && name_server_is(2));
    CHECK(count(&near.failed) == 0);

    connect_it(NETWORK_ETHERNET, false);
    breaks(over_ethernet, &near);
    CHECK(name_server_is(3));
    c = try_connect(outside, &new_one, &net);
    CHECK(net == 3);

    /* Back to automatic: the address goes, and the connection with it. */
    const NetworkInterface automatic = { .name = "wifi", .automatic = true };
    CHECK(network_set_interface(current, &automatic) == OK);
    breaks(c, &new_one);
    CHECK(!has_address(NETWORK_WIFI, 3));
    fix("wifi", 4);
    c = try_connect(address(4, 2), &changed, &net);
    CHECK(net == 4);
    connect_it(NETWORK_WIFI, false);
    breaks(c, &changed);
}

/* A server and a UDP port at the address of an interface, 10.9.4.1, while it has it. */
static void test_at_address(void)
{
    static Events s, u, after;
    NetworkAddress at = address(4, 1), own = { 0 };
    NetworkConnection *server, *udp, *c;

    connect_it(NETWORK_WIFI, true);
    for (int i = 0; i < 100 && !has_address(NETWORK_WIFI, 4); i++)
        thread_sleep(10);
    CHECK(network_serve(current, &at, &s, &server) == OK);
    CHECK(network_local_address(current, server, &own) == OK);
    CHECK(own.port != 0 && memcmp(own.bytes, at.bytes, 4) == 0);
    CHECK(network_open_udp(current, &at, &u, &udp) == OK);
    close_it(server, &s);
    close_it(udp, &u);

    connect_it(NETWORK_WIFI, false);
    CHECK(network_serve(current, &at, &after, &c) == ERROR_BAD_REQUEST);
    CHECK(network_open_udp(current, &at, &after, &c) == ERROR_BAD_REQUEST);
}

/* IDF forgets a fixed address when the interface's driver stops. */
static void test_comes_back(void)
{
    esp_netif_action_stop(netifs[NETWORK_WIFI], NULL, 0, NULL);
    esp_netif_action_start(netifs[NETWORK_WIFI], NULL, 0, NULL);
    connect_it(NETWORK_WIFI, true);
    for (int i = 0; i < 100 && !has_address(NETWORK_WIFI, 4); i++)
        thread_sleep(10);
    CHECK(has_address(NETWORK_WIFI, 4) && name_server_is(4));

    CHECK(driver_restart(only_network[0]) == OK);
    NetworkInterface wifi = read_interface(NETWORK_WIFI);
    CHECK(wifi.automatic && wifi.connected);
    CHECK(is_named(NETWORK_WIFI, CONFIG_LWIP_LOCAL_HOSTNAME));
    for (int i = 0; i < 100 && has_address(NETWORK_WIFI, 4); i++)
        thread_sleep(10);
    CHECK(!has_address(NETWORK_WIFI, 4));
}

/* lwIP gives up the searches of test_no_answer by itself. */
static void test_place_again(void)
{
    static Events o;
    uint64_t end_us = time_now_us() + NETWORK_WAIT_US;
    Error e;

    while ((e = network_find_address(current, "localhost", &o)) == ERROR_NO_MEMORY &&
           time_now_us() < end_us)
        thread_sleep(50);
    CHECK(e == OK && wait_past(&o.found, 0));
}

void kernel_main(void)
{
    only_network = network_only();
    network_test_begin();
    drivers_start(only_network);
    if (!current) {
        CHECK(!"the network is there");
        test_end();
    }

    test_nothing_connected();
    test_name();
    test_wifi();
    test_no_answer();
    test_both();
    test_at_address();
    test_comes_back();
    test_place_again();
    drop(NETWORK_WIFI);
    drop(NETWORK_ETHERNET);
    CHECK(!is_connected(NETWORK_WIFI) && !is_connected(NETWORK_ETHERNET));
    drivers_stop();
    CHECK(!current);
    test_end();
}
