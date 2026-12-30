/* What the files of net share.
 *
 * The locks, in the order in which they are taken: `calling` of a connection, or the one of search.c, both held
 * during calls to the driver; then net_lock, which never is, since the driver's events take it. */
#ifndef NET_INTERNAL_H
#define NET_INTERNAL_H

#include "devices/network.h"
#include "platform.h"

/* Covers the states and lists of all connections and searches. */
extern Lock net_lock;

/* Before a call to the driver. ERROR_GONE: there is none, and net_end isn't called. Without net_lock. */
Error net_begin(Device **d);

/* The same with net_lock held, for who has to look at something in the same moment. */
Error net_begin_locked(Device **d);
void net_end(Device *d);

/* A number that was never used, for the `owner` of the driver's calls. An event that comes late, about what
 * is gone, then finds nothing. With net_lock. */
void *net_new_owner(void);

/* Makes the thread `net` look for work. Also with net_lock. */
void net_wake(void);

/* Something in this folder came or went; key: its name. With net_lock. */
void net_connections_changed(const char *key);

#endif
