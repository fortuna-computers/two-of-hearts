/* Shared by the network*.c files only. */
#ifndef NETWORK_INTERNAL_H
#define NETWORK_INTERNAL_H

#include "devices/network.h"
#include "esp_err.h"
#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/tcpip.h"
#include "lwip/udp.h"
#include "platform.h"

#define NETWORK_CONNECTIONS 32
#define NETWORK_OPTIONS 2 /* NetworkOption */

typedef enum { KIND_TCP, KIND_SERVER, KIND_UDP, KIND_PING } Kind;

/* A UDP message that arrived. */
typedef struct Message Message;
struct Message {
    Message *next;
    struct pbuf *data;
    NetworkAddress from;
};

struct NetworkConnection {
    NetworkConnection *next; /* in network_connections, or in the visitors of its server */
    uint64_t number;         /* the newest has the highest */
    Kind kind;
    Device *device;
    void *owner;
    NetworkAddress local;
    bool wants_data; /* data_event is due when something arrives */

    /* TCP and servers. NULL once lwIP has freed it, or will do so by itself. */
    struct tcp_pcb *tcp;

    NetworkAddress other; /* TCP and pings */

    /* TCP */
    struct pbuf *received;     /* what wasn't read yet, or NULL */
    NetworkConnection *server; /* of a visitor not yet accepted; then NULL */
    bool options[NETWORK_OPTIONS];
    bool connecting;
    bool wants_room;  /* a send answered "try later" */
    bool ended;       /* end_sending was called */
    bool other_ended; /* nothing comes after what is in received */
    bool failed;      /* broken, or never opened */

    /* Servers: the visitors not yet accepted, the oldest first. */
    NetworkConnection *visitors;

    /* UDP */
    struct udp_pcb *udp;
    Message *messages, *last_message; /* the oldest and the newest */
    unsigned message_count;
    size_t message_bytes;

    /* Pings */
    uint64_t sent_us;
};

/* Two locks, always in this order: lwIP's own, which it holds in its thread and so during every
 * callback, and network_lock, which covers the connections. Both are held during the events. A
 * callback takes only the second. With it held, never create a tcp_pcb and never abort one that
 * still has its callbacks: lwIP would call them, and they take it too. */
extern Lock network_lock;
extern NetworkConnection *network_connections;
extern Device *network_device; /* NULL while it is stopped. network_lock covers it */
extern unsigned network_messages_lost; /* UDP, since the start of the computer */

/* Both locks, for a call. */
void network_enter(void);
void network_leave(void);

/* ---- network.c. With the locks held ---- */

/* On the list of connections, with a number. ERROR_NO_MEMORY if there are too many. */
Error network_add(Kind kind, Device *d, void *owner, NetworkConnection **out);

bool network_full(void);

/* Puts one made elsewhere on the list. Not when it is full. */
void network_link(NetworkConnection *c);

/* Off the list, and frees it. What it had of lwIP's must be gone. */
void network_remove(NetworkConnection *c);

/* For what lwIP answered to a call. */
Error network_error(err_t reason, const char *call);

ip_addr_t network_to_lwip(const NetworkAddress *a);
NetworkAddress network_from_lwip(const ip_addr_t *ip, uint16_t port);

/* Whether this side can have the address, which lwIP doesn't look at. OK also for all zeros. */
Error network_check_here(const NetworkAddress *a);

/* ---- network-tcp.c ---- */

Error network_tcp_connect(Device *d, const NetworkAddress *from, const NetworkAddress *to,
                          void *owner, NetworkConnection **out);
Error network_tcp_serve(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out);
Error network_tcp_accept(Device *d, NetworkConnection *server, void *owner,
                         NetworkConnection **out, NetworkAddress *from);
Error network_tcp_send(Device *d, NetworkConnection *c, const void *from, size_t size,
                       size_t *sent);
Error network_tcp_receive(Device *d, NetworkConnection *c, void *to, size_t size, size_t *got);
Error network_tcp_end_sending(Device *d, NetworkConnection *c);
Error network_tcp_set_option(Device *d, NetworkConnection *c, NetworkOption option, int value);
Error network_tcp_get_option(Device *d, NetworkConnection *c, NetworkOption option, int *value);

/* With the locks held. Gives back all that a connection or server has of lwIP's: no event comes
 * for it any more. reset: what is still to be sent is lost, and the other side is told. */
void network_tcp_close(NetworkConnection *c, bool reset);

/* ---- network-udp.c ---- */

Error network_udp_open(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out);
Error network_udp_send_to(Device *d, NetworkConnection *c, const NetworkAddress *to,
                          const void *from, size_t size);
Error network_udp_receive_from(Device *d, NetworkConnection *c, NetworkAddress *from, void *to,
                               size_t size, size_t *got);

/* With the locks held, as network_tcp_close. */
void network_udp_close(NetworkConnection *c);

/* ---- network-names.c ---- */

Error network_names_find_address(Device *d, const char *name, void *owner);

/* With network_lock held. Gives up the searches of this owner, or all of them: no event comes for
 * them any more. */
void network_names_cancel(const void *owner);
void network_names_cancel_all(void);

/* ---- network-ping.c ---- */

Error network_ping_send(Device *d, const NetworkAddress *to, unsigned size, void *owner);

/* ---- network-interfaces.c. Never with network_lock held ---- */

/* Once, after esp_netif_init. */
esp_err_t network_interfaces_init(void);

/* With lwIP's lock held. False while neither interface is connected. */
bool network_online(void);

/* The fixed addresses are forgotten, so that all become automatic, and the computer's name. */
void network_interfaces_forget(void);

Error network_interfaces_list(Device *d, NetworkInterface *list, unsigned size, unsigned *count);
Error network_interfaces_set(Device *d, const NetworkInterface *interface);

/* ERROR_BAD_REQUEST: also for a name over 32 letters, which IDF doesn't take. */
Error network_interfaces_set_name(Device *d, const char *name);

#endif
