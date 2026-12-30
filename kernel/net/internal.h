/* What the files of net share.
 *
 * The locks, in the order in which they are taken: `calling` of a connection, or the one of search.c, of
 * interfaces.c or of net-settings.c, all held during calls to the driver; then net_lock, which never is, since the driver's events take it. */
#ifndef NET_INTERNAL_H
#define NET_INTERNAL_H

#include "devices/network.h"
#include "net/address.h"
#include "platform.h"

/* Each has its own folders `connections` and `server`. */
typedef enum { NET_TCP, NET_UDP } Protocol;

/* Covers the states and lists of all connections and searches. */
extern Lock net_lock;

#define NET_INTERFACES 4 /* that a driver may have */

/* The settings are ready: from now on a change is saved. With net_lock. */
extern bool net_can_save;

/* Before a call to the driver. ERROR_GONE: there is none, and net_end isn't called. Without net_lock. */
Error net_begin(Device **d);

/* The same with net_lock held, for who has to look at something in the same moment. */
Error net_begin_locked(Device **d);
void net_end(Device *d);

/* Is there a way to get there? OK, ERROR_NETWORK_NONE, or the driver's error. Without net_lock. */
Error net_check(const Destination *to);

/* A number that was never used, for the `owner` of the driver's calls. An event that comes late, about what
 * is gone, then finds nothing. With net_lock. */
void *net_new_owner(void);

/* Makes the thread `net` look for work. Also with net_lock. */
void net_wake(void);

/* The time for the limits of net, which a test may give in place of time_now_us. */
uint64_t net_now_us(void);
void net_set_time(uint64_t (*now_us)(void));

/* Something in these folders came or went; its name. With net_lock. */
void net_connections_changed(Protocol protocol, const char *name);
void net_servers_changed(Protocol protocol, uint16_t port);
void net_interfaces_changed(const char *name);
void net_wifi_changed(void); /* /net/wifi itself */

#endif
