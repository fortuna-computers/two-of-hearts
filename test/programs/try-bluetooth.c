/* For Andre to try base2h's Bluetooth.
 *   (nothing)        lists what is near for 15 s
 *   pair ADDRESS     waits until a search finds it, and pairs, telling each step
 *   paired
 *   forget ADDRESS
 * In the end "all done" and 0, or what failed and 1. Also run by test/user/library.py. */
#include <stdbool.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

#define SEARCH_US (15 * 1000000)
#define FIND_US (60 * 1000000)
#define DEVICES_MOST 64

static B2hBluetoothDevice devices[DEVICES_MOST];

static int failed(const char *what, Error e)
{
    say("failed: %s: %s\n", what, res2h_error_text(e));
    return 1;
}

static const char *kind_text(B2hBluetoothKind kind)
{
    switch (kind) {
    case B2H_KEYBOARD: return "keyboard";
    case B2H_MOUSE: return "mouse";
    default: return "other";
    }
}

/* Addresses are the same in capitals or small letters. */
static bool same_address(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return false;
    return *a == *b;
}

/* Lists what is near until `wanted` is there (ERROR_NOT_FOUND: it never came), or, if it is NULL, says each list until
 * the time is over. */
static Error follow_search(B2hBluetoothSearch *search, const char *wanted, int64_t time_us)
{
    int64_t now, end;
    Error e = b2h_clock_uptime(&now);

    end = now + time_us;
    while (e == OK && now < end) {
        int count;

        e = b2h_bluetooth_search_list(search, devices, DEVICES_MOST, &count, (uint32_t)((end - now) / 1000 + 1));
        if (e == OK && !wanted)
            say("%d near:\n", count);
        for (int i = 0; e == OK && i < count; i++) {
            if (wanted && same_address(devices[i].address, wanted))
                return OK;
            if (!wanted)
                say("  %s, %s, %s, %d dBm%s\n", devices[i].address, devices[i].name, kind_text(devices[i].kind),
                    devices[i].signal, devices[i].close ? ", close" : "");
        }
        if (e == ERROR_TIME_LIMIT)
            e = OK;
        if (e == OK)
            e = b2h_clock_uptime(&now);
    }
    return e == OK && wanted ? ERROR_NOT_FOUND : e;
}

/* *failed: the pairing ran and didn't work, which was said. */
static Error follow_pairing(const char *address, bool *not_paired)
{
    B2hPairing *pairing;
    B2hPairingStep step = { 0 };
    Error e = b2h_bluetooth_pair(address, &pairing);

    if (e != OK)
        return e;
    say("pairing with %s\n", address);
    do {
        e = b2h_bluetooth_pair_next(pairing, &step, FOREVER);
        if (e == OK && step.state == B2H_PAIRING_NUMBER)
            say("type %s on it, then Enter\n", step.number);
    } while (e == OK && step.state != B2H_PAIRING_DONE && step.state != B2H_PAIRING_FAILED);
    b2h_bluetooth_pair_close(pairing);
    *not_paired = e == OK && step.state == B2H_PAIRING_FAILED;
    if (*not_paired)
        say("failed: not paired: %s\n", step.reason);
    else if (e == OK)
        say("paired\n");
    return e;
}

static int search(const char *address)
{
    B2hBluetoothSearch *search;
    bool not_paired = false;
    Error e = b2h_bluetooth_search_open(&search);

    if (e != OK)
        return failed("search", e);
    e = follow_search(search, address, address ? FIND_US : SEARCH_US);
    /* The search stays open while it pairs. */
    if (e == OK && address)
        e = follow_pairing(address, &not_paired);
    b2h_bluetooth_search_close(search);
    if (e != OK)
        return failed(address ? address : "search", e);
    if (not_paired)
        return 1;
    say("all done\n");
    return 0;
}

static int paired(void)
{
    int count;
    Error e = b2h_bluetooth_paired(devices, DEVICES_MOST, &count);

    if (e != OK)
        return failed("paired", e);
    say("%d paired:\n", count);
    for (int i = 0; i < count; i++)
        say("  %s, %s, %s, %s\n", devices[i].address, devices[i].name, kind_text(devices[i].kind),
            devices[i].connected ? "connected" : "away");
    say("all done\n");
    return 0;
}

static int forget(const char *address)
{
    Error e = b2h_bluetooth_forget(address);

    if (e != OK)
        return failed(address, e);
    say("all done\n");
    return 0;
}

int main(int count, char **args)
{
    if (count == 1)
        return search(NULL);
    if (count == 2 && strcmp(args[1], "paired") == 0)
        return paired();
    if (count == 3 && strcmp(args[1], "pair") == 0)
        return search(args[2]);
    if (count == 3 && strcmp(args[1], "forget") == 0)
        return forget(args[2]);
    say("failed: try-bluetooth, try-bluetooth pair ADDRESS, try-bluetooth paired, or try-bluetooth forget ADDRESS\n");
    return 1;
}
