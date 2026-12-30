/* Looks up the addresses of names, and the names of addresses, for all of net. The driver takes few searches at once, so the others wait
 * here for their turn. */
#ifndef NET_SEARCH_H
#define NET_SEARCH_H

#include "devices/network.h"

/* What was found, with OK: at least one address, IPv4 first; or the name. Gone after SearchDone returns. */
typedef struct {
    const NetworkAddress *list;
    unsigned count;
    const char *name;
} SearchAnswer;

/* Called once, with net_lock held, so it only notes the answer. */
typedef void SearchDone(void *owner, Error e, const SearchAnswer *answer);

void searches_init(void);

/* The addresses of a name. owner: whose it is, one search for each. ERROR_NO_MEMORY; any other error comes in
 * `done`. */
Error search_start(const char *name, void *owner, SearchDone *done);

/* The same, for the name of an address. ERROR_NOT_SUPPORTED, in `done`: the driver can't. */
Error search_start_name(const NetworkAddress *address, void *owner, SearchDone *done);

/* Gives it up, if it is still going on: `done` isn't called after this returns. Without net_lock. */
void search_cancel(const void *owner);

/* The thread `net`: gives the driver those that wait. */
void searches_run(void);

/* The driver's events. */
void search_found(const void *driver_owner, Error e, const NetworkAddress *list, unsigned count);
void search_found_name(const void *driver_owner, Error e, const char *name);

/* The driver is gone. With net_lock. */
void searches_lost(void);

extern unsigned searches_count; /* covered by net_lock */

#endif
