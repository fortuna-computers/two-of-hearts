/* The network's UDP: the driver's calls, and lwIP's callback for what arrives. */
#include "network_internal.h"

/* What a port keeps until it is read. The rest is thrown away and counted. */
#define MESSAGES_MAX 32
#define BYTES_MAX (64 * 1024)

#define SIZE_MAX_IPV4 65507 /* 64 KB without the headers of IP and UDP */

/* False if there is no room for it. With network_lock held. */
static bool keep_message(NetworkConnection *c, struct pbuf *data, const NetworkAddress *from)
{
    if (c->message_count == MESSAGES_MAX || c->message_bytes + data->tot_len > BYTES_MAX)
        return false;
    Message *m = mem_alloc(sizeof *m);
    if (!m)
        return false;
    *m = (Message){ .data = data, .from = *from };
    if (c->messages)
        c->last_message->next = m;
    else
        c->messages = m;
    c->last_message = m;
    c->message_count++;
    c->message_bytes += data->tot_len;
    return true;
}

static void drop_first_message(NetworkConnection *c)
{
    Message *m = c->messages;

    c->messages = m->next;
    c->message_count--;
    c->message_bytes -= m->data->tot_len;
    pbuf_free(m->data);
    mem_free(m);
}

static void message_arrived(void *arg, struct udp_pcb *pcb, struct pbuf *data,
                            const ip_addr_t *address, u16_t port)
{
    NetworkConnection *c = arg;
    NetworkAddress from = network_from_lwip(address, port);

    (void)pcb;
    lock(&network_lock);
    if (!keep_message(c, data, &from)) {
        pbuf_free(data);
        network_messages_lost++;
    } else if (c->wants_data) {
        c->wants_data = false;
        network_data_event(c->device, c->owner);
    }
    unlock(&network_lock);
}

/* With the locks held. */
static Error bind_to(NetworkConnection *c, const NetworkAddress *at)
{
    const ip_addr_t address = network_to_lwip(at);
    Error e = network_check_here(at);

    if (e != OK)
        return e;
    c->udp = udp_new_ip_type(IPADDR_TYPE_V4);
    return c->udp ? network_error(udp_bind(c->udp, &address, at->port), "udp_bind")
                  : ERROR_NO_MEMORY;
}

Error network_udp_open(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out)
{
    NetworkConnection *c;

    network_enter();
    Error e = network_add(KIND_UDP, d, owner, &c);
    if (e == OK) {
        e = bind_to(c, at);
        if (e == OK) {
            ip_set_option(c->udp, SOF_BROADCAST);
            udp_recv(c->udp, message_arrived, c);
            c->local = network_from_lwip(&c->udp->local_ip, c->udp->local_port);
            *out = c;
        } else {
            network_udp_close(c);
            network_remove(c);
        }
    }
    network_leave();
    return e;
}

Error network_udp_send_to(Device *d, NetworkConnection *c, const NetworkAddress *to,
                          const void *from, size_t size)
{
    (void)d;
    if (to->v6)
        return ERROR_NOT_SUPPORTED;
    if (to->port == 0 || size > SIZE_MAX_IPV4 || c->kind != KIND_UDP) /* its kind never changes */
        return ERROR_BAD_REQUEST;

    ip_addr_t address = network_to_lwip(to);
    struct pbuf *data = pbuf_alloc(PBUF_TRANSPORT, (u16_t)size, PBUF_RAM);
    if (!data)
        return ERROR_NO_MEMORY;
    if (size > 0)
        pbuf_take(data, from, (u16_t)size);

    LOCK_TCPIP_CORE();
    Error e = network_error(udp_sendto(c->udp, data, &address, to->port), "udp_sendto");
    UNLOCK_TCPIP_CORE();
    pbuf_free(data);
    return e;
}

Error network_udp_receive_from(Device *d, NetworkConnection *c, NetworkAddress *from, void *to,
                               size_t size, size_t *got)
{
    Error e = OK;

    (void)d;
    *got = 0;
    lock(&network_lock);
    if (c->kind != KIND_UDP) {
        e = ERROR_BAD_REQUEST;
    } else if (!c->messages) {
        c->wants_data = true;
        e = ERROR_NETWORK_TRY_LATER;
    } else {
        const Message *m = c->messages;
        size_t whole = m->data->tot_len;

        pbuf_copy_partial(m->data, to, (u16_t)(size < whole ? size : whole), 0);
        *got = whole;
        *from = m->from;
        drop_first_message(c);
    }
    unlock(&network_lock);
    return e;
}

void network_udp_close(NetworkConnection *c)
{
    if (c->udp)
        udp_remove(c->udp);
    c->udp = NULL;
    while (c->messages)
        drop_first_message(c);
}
