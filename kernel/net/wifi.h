/* /net/wifi: the networks nearby, the known ones, and the thread that joins them.
 * Full description: doc/internals/net.md
 *
 * net_lock covers all that is here. It is never held during a call to the driver. */
#ifndef NET_WIFI_H
#define NET_WIFI_H

#include "devices/wifi.h"
#include "part.h"
#include "resolver/resource.h"

#define WIFI_NAME_SIZE sizeof((WifiNetwork *)0)->name
#define WIFI_PASSWORD_SIZE 64

/* ---- /net/wifi/settings: wifi-settings.c ---- */

typedef struct {
    bool on;
    char country[3]; /* "": not set */
} WifiSettings;

extern WifiSettings wifi_settings;
extern Resource wifi_settings_database;

/* Reads what was saved. When the settings are ready. Without net_lock. */
void wifi_settings_read(void);

/* For the values of the part. */
Error wifi_change_on(const ValueData *to);
Error wifi_change_country(const ValueData *to);

/* ---- /net/wifi/nearby: wifi-nearby.c ---- */

typedef struct NearbyNetwork NearbyNetwork;
struct NearbyNetwork {
    NearbyNetwork *next;
    WifiNetwork network;
    uint64_t heard_us; /* the last time */
};

extern NearbyNetwork *nearby_networks;
extern Resource wifi_nearby_database;
extern const Value nearby_values[]; /* of each, for the part */

/* Can a network with this name be shown, and joined? */
bool wifi_name_is_right(const char *name);

/* The key of a network in a database, for resolver_changed. */
#define WIFI_KEY_SIZE (2 * WIFI_NAME_SIZE)
const char *wifi_key(const char *name, char key[WIFI_KEY_SIZE]);

/* A search found it. */
void nearby_heard(const WifiNetwork *network);

/* Takes away those that weren't heard for long. When the next one goes, or UINT64_MAX. */
uint64_t nearby_expire(uint64_t now_us);

void nearby_forget_all(void);

/* ---- /net/wifi/known: wifi-known.c ---- */

typedef enum { KNOWN_JOINING, KNOWN_CONNECTED, KNOWN_AWAY, KNOWN_FAILED } KnownState;

typedef struct KnownNetwork KnownNetwork;
struct KnownNetwork {
    KnownNetwork *next;
    char name[WIFI_NAME_SIZE];
    char password[WIFI_PASSWORD_SIZE];     /* "": none. The one that worked */
    char new_password[WIFI_PASSWORD_SIZE]; /* of a first join, until it works */
    bool worked;                           /* it was joined once, so it is joined by itself */
    bool saved;
    KnownState state;
    Error error;            /* of the last time that joining it failed; OK after a success */
    unsigned failed_number; /* KNOWN_FAILED: a later one has a higher number */
    bool removed;           /* only during an update */

    /* While the best one is chosen: */
    bool heard, tried;
    int signal;
};

extern KnownNetwork *known_networks;
extern Resource wifi_known_database;
extern const Value known_values[]; /* of each, for the part */

/* NULL: there is none. */
KnownNetwork *known_find(const char *name);

/* Tells who subscribed too. error: why joining failed; OK if it didn't. */
void known_set_state(KnownNetwork *k, KnownState state, Error error);

/* Those that never worked and failed too long ago go away. */
void known_limit_failed(void);

/* ---- The thread: wifi.c ---- */

typedef enum {
    WIFI_OFF, /* or there is no device, or the settings aren't ready */
    WIFI_IDLE,
    WIFI_CHOOSING, /* it looks for the known ones */
    WIFI_JOINING,
    WIFI_CONNECTED,
    WIFI_WAITING, /* until it looks again */
} WifiState;

extern WifiState wifi_state;
extern const char *const wifi_state_names[];
extern const char *wifi_network_name; /* that it is joining or joined, or NULL */

void net_wifi_init(void);
void net_wifi_settings_ready(void);

/* inside: what comes after /net/wifi/. ERROR_FILE_NOT_FOUND if there is no device. "" isn't for here. */
Error net_wifi_open(const char *inside, Resource **resource);
Error net_wifi_list(Names *names);

/* Is there a device? Without net_lock. */
bool net_wifi_is_there(void);

/* Makes the thread look for work. Also without net_lock. */
void net_wifi_wake(void);

/* Somebody has `nearby` open, or nobody any more. */
void net_wifi_want_nearby(bool wanted);

/* Can a network be joined now for the first time, or with another password? ERROR_GONE: there is no device.
 * ERROR_BAD_REQUEST: the radio is off. ERROR_IN_USE: another first join is running, and won't be removed. */
Error net_wifi_can_join(void);

/* Joins this one with its new_password. After net_wifi_can_join. */
void net_wifi_join_first(KnownNetwork *k);

/* It is about to be freed. */
void net_wifi_forget(const KnownNetwork *k);

/* The signal of the present network. Without net_lock, since it asks the driver. */
Error net_wifi_signal(int *signal);

#endif
