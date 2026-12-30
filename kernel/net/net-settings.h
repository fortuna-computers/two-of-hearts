/* /net/settings: the computer's name and the clock from the internet, kept in /settings/system.
 * Full description: doc/internals/net.md */
#ifndef NET_SETTINGS_H
#define NET_SETTINGS_H

#include "net/address.h"
#include "part.h"
#include "resolver/resource.h"

typedef struct {
    char name[NETWORK_NAME_SIZE];
    bool set_clock;
    char clock_server[HOST_SIZE + sizeof ":65535" - 1]; /* a host, maybe with a port */
} NetSettings;

/* With net_lock. Changed only by net-settings.c. */
extern NetSettings net_settings;

/* The database. */
extern Resource net_settings_database;

void net_settings_init(void);

/* Reads what was saved. When the settings are ready. */
void net_settings_read(void);

/* Tells the driver the name. In the thread `net`. */
void net_settings_give(void);

/* For the values of the part. What they change is saved too, and who subscribed is told. */
Error net_change_name(const ValueData *to);
Error net_change_set_clock(const ValueData *to);
Error net_change_clock_server(const ValueData *to);

#endif
