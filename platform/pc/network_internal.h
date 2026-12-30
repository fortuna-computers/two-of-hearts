/* Shared by the network*.c files only. */
#ifndef NETWORK_INTERNAL_H
#define NETWORK_INTERNAL_H

#include "devices/network.h"
#include "platform.h"

#define NETWORK_CONNECTIONS 32

typedef enum { KIND_TCP, KIND_SERVER, KIND_UDP, KIND_PING } Kind;

struct NetworkConnection {
    NetworkConnection *next;
    uint64_t number; /* never reused, so that an old epoll event finds nothing */
    Kind kind;
    int fd; /* -1 once the thread has cut it */
    void *owner;
    bool outside;     /* TCP and ping: the other side isn't 127.x.x.x */
    bool cut;         /* there is no connection any more: the thread closes it and tells */
    uint64_t sent_us; /* ping: when it was sent */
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
extern Device *network_device; /* NULL while the driver is stopped */

/* ---- network-thread.c. With the lock held ---- */

/* Takes over fd, also on an error, which closes it. */
Error network_add(Kind kind, int fd, void *owner, NetworkConnection **out);

/* Only after connect, listen or bind: before, Linux would report a false hang-up. */
void network_watch(const NetworkConnection *c);

/* Closes it and takes it off the list, without events. */
void network_drop(NetworkConnection *c);

/* Makes the thread look at what changed. Nothing without a thread. */
void network_wake(void);

/* The driver's start and stop, without the lock. */
Error network_start(void);
void network_stop(void);

/* ---- network.c ---- */

/* For what failed at once. port: the one being taken, 0 if the call takes none. */
Error network_error(int reason, const char *call, unsigned port);

/* With the lock held. Without a connection, throws away the messages from outside at the head
 * of a UDP port's queue. True if one is left to receive. */
bool network_discard_outside(const NetworkConnection *c);

/* ---- network-names.c. With the lock held ---- */

/* Gives up the searches of this owner, or all of them: no event comes for them any more. */
void network_names_cancel(const void *owner);
void network_names_cancel_all(void);

/* The driver's calls. */
Error network_names_find_address(Device *d, const char *name, void *owner);
Error network_names_find_name(Device *d, const NetworkAddress *address, void *owner);

/* ---- network-interfaces.c ---- */

/* With the lock held. False while neither interface is connected. */
bool network_online(void);

/* With the lock held. How many interfaces_changed events are to be sent, which this forgets. */
unsigned network_take_changes(void);

/* The computer's name, only shown. "" until the module gives one. The lock covers it. */
extern char network_name[NETWORK_NAME_SIZE];

/* With the lock held, for a start of the driver: the fixed addresses and the name are forgotten. */
void network_forget_settings(void);

/* The driver's calls. */
Error network_interfaces_list(Device *d, NetworkInterface *list, unsigned size, unsigned *count);
Error network_interfaces_set(Device *d, const NetworkInterface *interface);
Error network_interfaces_set_name(Device *d, const char *name);

#endif
