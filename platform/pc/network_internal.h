/* Shared by network.c and network-thread.c only. */
#ifndef NETWORK_INTERNAL_H
#define NETWORK_INTERNAL_H

#include "devices/network.h"
#include "platform.h"

#define NETWORK_CONNECTIONS 32

typedef enum { KIND_TCP, KIND_SERVER, KIND_UDP } Kind;

struct NetworkConnection {
    NetworkConnection *next;
    uint64_t number; /* never reused, so that an old epoll event finds nothing */
    Kind kind;
    int fd;
    void *owner;
    uint16_t asked_port; /* what local_address shows; 0: the real one */
    bool connecting;
    bool wants_room;  /* a send answered "try later" */
    bool ended;       /* end_sending was called */
    bool failed;      /* TCP: broken, or never opened */
    bool failed_told; /* failed_event was sent */
};

/* Covers the list and the connections, and is held during the events. */
extern Lock network_lock;
extern NetworkConnection *network_connections;
extern unsigned network_count;

/* ---- network-thread.c. With the lock held ---- */

/* Takes over fd, also on an error, which closes it. */
Error network_add(Kind kind, int fd, void *owner, NetworkConnection **out);

/* Only after connect, listen or bind: before, Linux would report a false hang-up. */
void network_watch(const NetworkConnection *c);

/* Closes it and takes it off the list, without events. */
void network_drop(NetworkConnection *c);

/* The driver's start and stop, without the lock. */
Error network_start(void);
void network_stop(void);

/* ---- network.c ---- */

/* For what failed at once. port: the one being taken, 0 if the call takes none. */
Error network_error(int reason, const char *call, unsigned port);

#endif
