/* Wi-Fi control: searching, joining and leaving networks.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_WIFI_H
#define DEVICES_WIFI_H

#include "driver.h"

typedef struct {
    char name[33];
    int signal; /* in dBm: -40 is strong, -90 almost nothing */
    bool needs_password;
} WifiNetwork;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*set_on)(Device *, bool on);
    Error (*set_country)(Device *, const char *code);
    Error (*search)(Device *, unsigned seconds);
    Error (*stop_search)(Device *);
    Error (*join)(Device *, const char *name, const char *password);
    Error (*leave)(Device *);
    Error (*signal)(Device *, int *signal);
} WifiDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*nearby_event)(Device *, const WifiNetwork *);
    void (*search_ended_event)(Device *);
    void (*joined_event)(Device *, Error);
    void (*dropped_event)(Device *);
} WifiEvents;

/* ---- Calls: from the module to the driver ----
 * The radio starts off. While it is off, all but the first two give ERROR_BAD_REQUEST. */

/* Turns the radio on or off. Off also ends the search and leaves the network. */
static inline Error wifi_set_on(Device *d, bool on)
{
    return DEVICE_CALL(WifiDriver, d, set_on, (d, on));
}

/* Sets the country, which decides the channels allowed: two letters, such as "BR".
 * ERROR_BAD_REQUEST while the radio is on. */
static inline Error wifi_set_country(Device *d, const char *code)
{
    return DEVICE_CALL(WifiDriver, d, set_country, (d, code));
}

/* Searches for this many seconds, and returns at once. Ends with one search ended event.
 * ERROR_BAD_REQUEST if a search is running, or if `seconds` is 0. */
static inline Error wifi_search(Device *d, unsigned seconds)
{
    return DEVICE_CALL(WifiDriver, d, search, (d, seconds));
}

/* Ends the search now. No nearby or search ended event comes for it after this returns.
 * Harmless if there is none. */
static inline Error wifi_stop_search(Device *d)
{
    return DEVICE_CALL(WifiDriver, d, stop_search, (d));
}

/* Joins a network, leaving the present one, and returns at once. Ends with one joined event.
 * `password` is NULL if there is none. It doesn't need to have been found by a search. */
static inline Error wifi_join(Device *d, const char *name, const char *password)
{
    return DEVICE_CALL(WifiDriver, d, join, (d, name, password));
}

/* Leaves the network, or gives up joining. No joined or dropped event comes for it after this. */
static inline Error wifi_leave(Device *d)
{
    return DEVICE_CALL(WifiDriver, d, leave, (d));
}

/* The present signal of the joined network. ERROR_BAD_REQUEST if there is none. */
static inline Error wifi_signal(Device *d, int *signal)
{
    return DEVICE_CALL(WifiDriver, d, signal, (d, signal));
}

/* ---- Events: from the driver to the module, always from a thread ---- */

/* The search found a network, or found it again, perhaps with another signal. One event for
 * all the access points with the same name, with the strongest signal. */
static inline void wifi_nearby_event(Device *d, const WifiNetwork *network)
{
    DEVICE_EVENT(WifiEvents, d, nearby_event, (d, network));
}

/* The time is over. Every network in range was reported at least once, if the time was enough
 * for all channels (about 3 seconds). */
static inline void wifi_search_ended_event(Device *d)
{
    DEVICE_EVENT(WifiEvents, d, search_ended_event, (d));
}

/* Joining ended: OK, ERROR_WIFI_WRONG_PASSWORD or ERROR_WIFI_NOT_IN_RANGE. Comes within 30 s.
 * The address comes later, with network_interfaces_changed_event. */
static inline void wifi_joined_event(Device *d, Error error)
{
    DEVICE_EVENT(WifiEvents, d, joined_event, (d, error));
}

/* The connection was lost. The driver doesn't try again: the module decides when. */
static inline void wifi_dropped_event(Device *d)
{
    DEVICE_EVENT(WifiEvents, d, dropped_event, (d));
}

#endif
