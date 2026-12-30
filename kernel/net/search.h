/* Looks up the addresses of names, for all of net. The driver takes few searches at once, so the others wait
 * here for their turn. */
#ifndef NET_SEARCH_H
#define NET_SEARCH_H

#include "devices/network.h"

/* Called once, with net_lock held, so it only notes the answer. IPv4 comes first. With OK there is at least one
 * address; the list is gone afterwards. */
typedef void SearchDone(void *owner, Error e, const NetworkAddress *list, unsigned count);

void searches_init(void);

/* owner: whose it is, one search for each. ERROR_NO_MEMORY; any other error comes in `done`. */
Error search_start(const char *name, void *owner, SearchDone *done);

/* Gives it up, if it is still going on: `done` isn't called after this returns. Without net_lock. */
void search_cancel(const void *owner);

/* The thread `net`: gives the driver those that wait. */
void searches_run(void);

/* The driver's event. */
void search_found(const void *driver_owner, Error e, const NetworkAddress *list, unsigned count);

/* The driver is gone. With net_lock. */
void searches_lost(void);

extern unsigned searches_count; /* covered by net_lock */

#endif
