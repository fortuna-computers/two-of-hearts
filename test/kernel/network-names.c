/* The network's names, ping and list of interfaces, through network.h, in the emulator and on the
 * Nano. It needs no network. test/pc/network-names.c has what needs Linux or the emulator's cable,
 * and test/nano/interfaces.c what needs an interface of the Nano. */
#include "devices/network.h"

#include <string.h>

#include "network-common.h"
#include "test.h"

#define WIFI 1 /* its place in the list of interfaces */

static Driver **only_network;

/* ---- Names ---- */

static void test_names(void)
{
    static Events localhost, capitals, plain, other, missing;
    static char long_name[255];

    CHECK(find("localhost", &localhost) == OK);
    CHECK(localhost.addresses >= 1 && localhost.address.bytes[0] == 127 &&
          localhost.address.port == 0);
    CHECK(find("LocalHost", &capitals) == OK && capitals.address.bytes[0] == 127);
    CHECK(find("127.0.0.1", &plain) == OK && plain.addresses == 1 &&
          plain.address.bytes[0] == 127 && plain.address.bytes[3] == 1);
    CHECK(find("10.0.0.7", &other) == OK && other.addresses == 1 && other.address.bytes[0] == 10 &&
          other.address.bytes[3] == 7);
    Error e = find("no-such-name.invalid", &missing);
    CHECK(e == ERROR_NETWORK_NOT_FOUND || e == ERROR_NETWORK_UNREACHABLE);
    CHECK(missing.addresses == 0);

    CHECK(network_find_address(current, "", &missing) == ERROR_BAD_REQUEST);
    memset(long_name, 'a', 254);
    CHECK(network_find_address(current, long_name, &missing) == ERROR_BAD_REQUEST);
    thread_sleep(50);
    CHECK(count(&localhost.found) == 1 && count(&missing.found) == 1);
}

static void test_give_up(void)
{
    static Events given_up, restarted, after;

    CHECK(network_find_address(current, "one.invalid", &given_up) == OK);
    CHECK(network_cancel(current, &given_up) == OK);
    forget(&given_up);
    CHECK(network_cancel(current, &given_up) == OK); /* there is none */
    CHECK(network_find_address(current, "two.invalid", &restarted) == OK);
    CHECK(driver_restart(only_network[0]) == OK);
    forget(&restarted);
    CHECK(find("localhost", &after) == OK);
}

/* ---- Ping ---- */

static void test_ping(void)
{
    static Events o[4], cancelled, wrong;
    static const unsigned sizes[] = { 0, 56, 1472, 56 };
    NetworkAddress to = local(0);

    for (int i = 0; i < 4; i++) { /* all at once */
        Error e = network_ping(current, &to, sizes[i], &o[i]);

        if (i == 0 && e == ERROR_NOT_SUPPORTED) {
            printf("skipped: this PC doesn't allow pings\n");
            return;
        }
        CHECK(e == OK);
    }
    for (int i = 0; i < 4; i++)
        if (wait_past(&o[i].ping, 0))
            CHECK(o[i].error == OK);
    CHECK(network_cancel(current, &o[0]) == OK); /* it has ended */

    CHECK(network_ping(current, &to, 56, &cancelled) == OK);
    CHECK(network_cancel(current, &cancelled) == OK);
    int seen = count(&cancelled.ping); /* the answer may have been faster */
    thread_sleep(50);
    CHECK(count(&cancelled.ping) == seen);
    for (int i = 0; i < 4; i++)
        CHECK(count(&o[i].ping) == 1);

    CHECK(network_ping(current, &to, 1473, &wrong) == ERROR_BAD_REQUEST);
    to.v6 = true;
    CHECK(network_ping(current, &to, 0, &wrong) == ERROR_NOT_SUPPORTED);
}

/* ---- Interfaces ---- */

static NetworkAddress address(uint8_t last)
{
    return (NetworkAddress){ .bytes = { 10, 1, 2, last } };
}

static void test_wrong_interfaces(void)
{
    NetworkInterface wanted = { .name = "wlan0" };

    CHECK(network_set_interface(current, &wanted) == ERROR_BAD_REQUEST);
    wanted = (NetworkInterface){ .name = "wifi", .prefix = 33 };
    CHECK(network_set_interface(current, &wanted) == ERROR_BAD_REQUEST);
    wanted.prefix = 24;
    wanted.gateway.v6 = true;
    CHECK(network_set_interface(current, &wanted) == ERROR_BAD_REQUEST);
}

/* The Wi-Fi's, which isn't connected. */
static void test_interfaces(void)
{
    NetworkInterface list[2] = { 0 };
    unsigned n = 0;

    CHECK(network_interfaces(current, list, 1, &n) == OK && n == 2);
    CHECK(strcmp(list[0].name, "ethernet") == 0 && list[0].automatic && list[1].name[0] == 0);
    NetworkInterface wifi = read_interface(WIFI);
    CHECK(strcmp(wifi.name, "wifi") == 0 && !wifi.connected && wifi.automatic);
    CHECK(is_zero(&wifi.address) && is_zero(&wifi.gateway) && is_zero(&wifi.name_server) &&
          wifi.prefix == 0);

    const NetworkInterface fixed = { .name = "wifi", .connected = true, .prefix = 24,
                                     .address = address(3), .gateway = address(1),
                                     .name_server = address(2) };
    int seen = count(&interfaces_changed);
    CHECK(network_set_interface(current, &fixed) == OK);
    wait_past(&interfaces_changed, seen);
    wifi = read_interface(WIFI);
    CHECK(!wifi.automatic && !wifi.connected && wifi.prefix == 24);
    CHECK(wifi.address.bytes[3] == 3 && wifi.gateway.bytes[3] == 1 &&
          wifi.name_server.bytes[3] == 2);
    seen = count(&interfaces_changed);
    CHECK(network_set_interface(current, &fixed) == OK); /* nothing new */
    thread_sleep(50);
    CHECK(count(&interfaces_changed) == seen);

    const NetworkInterface automatic = { .name = "wifi", .automatic = true };
    CHECK(network_set_interface(current, &automatic) == OK);
    wait_past(&interfaces_changed, seen);
    wifi = read_interface(WIFI);
    CHECK(wifi.automatic && is_zero(&wifi.address));

    /* A restart forgets a fixed address. */
    CHECK(network_set_interface(current, &fixed) == OK);
    CHECK(driver_restart(only_network[0]) == OK);
    CHECK(read_interface(WIFI).automatic);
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

    test_names();
    test_give_up();
    test_ping();
    test_wrong_interfaces();
    test_interfaces();
    drivers_stop();
    CHECK(!current);
    test_end();
}
