/* The network's ping. All pings share one raw_pcb, which gets every ICMP message that arrives: lwIP
 * still uses a raw_pcb after its callback, so a ping couldn't free its own when the answer comes. */
#include <string.h>

#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/ip4.h"
#include "lwip/raw.h"
#include "network_internal.h"

#define PING_MAX 1472 /* what fits in one Ethernet frame */

static struct raw_pcb *pings; /* never removed. lwIP's lock covers it */

/* ---- What tells whose answer it is: the number of the ping, in the two fields of ICMP ---- */

static void put_number(struct icmp_echo_hdr *header, const NetworkConnection *c)
{
    header->id = lwip_htons((u16_t)(c->number >> 16));
    header->seqno = lwip_htons((u16_t)c->number);
}

static bool is_from(const NetworkConnection *c, const struct icmp_echo_hdr *header,
                    const NetworkAddress *to)
{
    struct icmp_echo_hdr own;

    put_number(&own, c);
    return c->kind == KIND_PING && own.id == header->id && own.seqno == header->seqno &&
           memcmp(c->other.bytes, to->bytes, 4) == 0;
}

/* ---- What arrives, in lwIP's thread ---- */

/* Ends the ping to this address with this header. False if there is none. */
static bool end_ping(const struct icmp_echo_hdr *header, const ip_addr_t *to, Error error)
{
    NetworkAddress address = network_from_lwip(to, 0);

    lock(&network_lock);
    NetworkConnection *c = network_connections;
    while (c && !is_from(c, header, &address))
        c = c->next;
    if (c) {
        Device *d = c->device;
        void *owner = c->owner;
        uint32_t passed_us = (uint32_t)(time_now_us() - c->sent_us);

        network_remove(c);
        network_ping_event(d, owner, error, passed_us);
    }
    unlock(&network_lock);
    return c != NULL;
}

/* A computer on the way says that a message of ours can't be delivered. The message's beginning comes
 * with it, from `at` on. */
static void undelivered(const struct pbuf *data, u16_t at)
{
    struct ip_hdr ip;
    struct icmp_echo_hdr header;
    ip_addr_t to;

    if (pbuf_copy_partial(data, &ip, sizeof ip, at) != sizeof ip || IPH_PROTO(&ip) != IP_PROTO_ICMP)
        return;
    at = (u16_t)(at + IPH_HL_BYTES(&ip));
    if (pbuf_copy_partial(data, &header, sizeof header, at) != sizeof header ||
        ICMPH_TYPE(&header) != ICMP_ECHO)
        return;
    ip_addr_copy_from_ip4(to, ip.dest);
    end_ping(&header, &to, ERROR_NETWORK_UNREACHABLE);
}

/* The result: whether the message was for us only, and is freed. The others are lwIP's, which
 * answers the pings of other computers, and our own to 127.0.0.1. */
static u8_t message_arrived(void *arg, struct raw_pcb *pcb, struct pbuf *data, const ip_addr_t *from)
{
    struct icmp_echo_hdr header; /* the other kinds have the same size */
    u16_t at = IPH_HL_BYTES((const struct ip_hdr *)data->payload);

    (void)arg;
    (void)pcb;
    if (pbuf_copy_partial(data, &header, sizeof header, at) != sizeof header)
        return 0;
    if (ICMPH_TYPE(&header) == ICMP_ER && end_ping(&header, from, OK)) {
        pbuf_free(data);
        return 1;
    }
    if (ICMPH_TYPE(&header) == ICMP_DUR)
        undelivered(data, (u16_t)(at + sizeof header));
    return 0;
}

/* ---- The call ---- */

/* With the locks held. */
static bool ready(void)
{
    if (!pings) {
        pings = raw_new_ip_type(IPADDR_TYPE_V4, IP_PROTO_ICMP);
        if (pings)
            raw_recv(pings, message_arrived, NULL);
    }
    return pings != NULL;
}

/* With the locks held. */
static Error send_ping(NetworkConnection *c, struct pbuf *data)
{
    struct icmp_echo_hdr *header = data->payload;
    ip_addr_t to = network_to_lwip(&c->other);

    memset(data->payload, 0, data->len);
    ICMPH_TYPE_SET(header, ICMP_ECHO);
    put_number(header, c);
    header->chksum = inet_chksum(data->payload, data->len);
    c->sent_us = time_now_us();
    return network_error(raw_sendto(pings, data, &to), "raw_sendto");
}

Error network_ping_send(Device *d, const NetworkAddress *to, unsigned size, void *owner)
{
    NetworkConnection *c;

    if (to->v6)
        return ERROR_NOT_SUPPORTED;
    if (size > PING_MAX)
        return ERROR_BAD_REQUEST;

    struct pbuf *data = pbuf_alloc(PBUF_IP, (u16_t)(sizeof(struct icmp_echo_hdr) + size), PBUF_RAM);
    if (!data)
        return ERROR_NO_MEMORY;

    network_enter();
    Error e = ready() ? network_add(KIND_PING, d, owner, &c) : ERROR_NO_MEMORY;
    if (e == OK) {
        c->other = *to;
        e = send_ping(c, data);
        if (e != OK)
            network_remove(c);
    }
    network_leave();
    pbuf_free(data);
    return e;
}
