/* Kshell's commands on the emulator's own drivers. */
#include "devices/network.h"
#include "driver.h"
#include "kshell/output.h"
#include "pc.h"

static Device *network;

static void added_event(Device *d)
{
    network = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    network = NULL;
}

static NetworkEvents events = { .common = { "network", added_event, removed_event } };

static void test_sound(void)
{
    PRINTS("set sound.volume 40", "sound.volume is 40\n");
    PRINTS("show sound.volume", "* volume  40  in percent, until the driver restarts\n"
                                "  it can be set to a number from 0 to 100\n");
    PRINTS("do sound restart", "ok\n");
    PRINTS("show sound.volume", "* volume  100  in percent, until the driver restarts\n"
                                "  it can be set to a number from 0 to 100\n");
    PRINTS("show sound", NULL);
    CHECK(printed("  errors           0 ") && printed("  restarts         1\n"));
    CHECK(printed("      name PC sound\n"));
    PRINTS("show", NULL);
    CHECK(printed("sound     working         0 errors      1 restart\n"));
}

static void test_network(void)
{
    static int owner;
    NetworkConnection *server;

    PRINTS("show network.connections",
           "  connections  0 items  also servers, UDP ports and pings\n");
    CHECK(network && network_serve(network, &(NetworkAddress){ 0 }, &owner, &server) == OK);
    PRINTS("show network", NULL);
    CHECK(printed("  connections      1 item "));
    CHECK(printed("kind server, port 0, connecting no, failed no\n"));
    CHECK(network_close(network, server) == OK);
    PRINTS("show network.connections",
           "  connections  0 items  also servers, UDP ports and pings\n");
}

void kernel_main(void)
{
    events_register(&events.common);
    drivers_start(platform_drivers);
    PRINTS("check", "Nothing looks wrong.\n");
    test_sound();
    test_network();
    test_end();
}
