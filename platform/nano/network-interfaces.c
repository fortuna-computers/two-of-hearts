/* The network's two interfaces, `ethernet` and `wifi`. Each belongs to its own driver, which makes it
 * and connects it; here are its addresses, and what is told of it. */
#include <string.h>

#include "esp_event.h"
#include "esp_netif.h" /* first: the next one needs it */
#include "esp_netif_net_stack.h"
#include "log.h"
#include "lwip/dns.h"
#include "lwip/netif.h"
#include "network.h"
#include "network_internal.h"

#define INTERFACES 2
#define NAME_MAX_LENGTH 32 /* IDF's limit for a hostname */

static const char *const names[INTERFACES] = { "ethernet", "wifi" };
/* With both connected, the highest is used. */
static const int priorities[INTERFACES] = { 110, 100 };

/* lwIP's lock covers them, and not network_lock: changing an address breaks connections, whose
 * callback takes network_lock. */
static struct {
    esp_netif_t *netif; /* NULL while its driver has none */
    bool is_fixed;
    NetworkInterface fixed; /* what set_interface gave, if is_fixed */
    bool to_apply;          /* the netif doesn't have these settings yet */
} interfaces[INTERFACES];

/* The computer's, told to the router with each question for an address. lwIP's lock covers it too. */
static char computer_name[NAME_MAX_LENGTH + 1] = CONFIG_LWIP_LOCAL_HOSTNAME;

bool network_online(void)
{
    for (int i = 0; i < INTERFACES; i++)
        if (esp_netif_is_netif_up(interfaces[i].netif)) /* false for NULL */
            return true;
    return false;
}

/* ---- Changing an interface, in lwIP's thread ---- */

static void check(esp_err_t e, const char *call)
{
    if (e != ESP_OK)
        log_error("network", "%s: %s", call, esp_err_to_name(e));
}

/* The interface's own list, which lwIP uses while this is the interface in use. */
static void set_name_server(esp_netif_t *netif, const NetworkAddress *address)
{
    ip_addr_t first = network_to_lwip(address);

    for (u8_t i = 0; i < DNS_MAX_SERVERS; i++)
        dns_setserver_with_netif(esp_netif_get_netif_impl(netif), i, i == 0 ? &first : IP_ADDR_ANY);
}

static void make_fixed(esp_netif_t *netif, const NetworkInterface *to)
{
    esp_netif_ip_info_t info = { 0 };
    esp_err_t e = esp_netif_dhcpc_stop(netif);

    if (e != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
        check(e, "esp_netif_dhcpc_stop");
    memcpy(&info.ip.addr, to->address.bytes, 4);
    memcpy(&info.gw.addr, to->gateway.bytes, 4);
    info.netmask.addr = to->prefix ? lwip_htonl(UINT32_MAX << (32 - to->prefix)) : 0;
    check(esp_netif_set_ip_info(netif, &info), "esp_netif_set_ip_info");
    set_name_server(netif, &to->name_server);
}

static void make_automatic(esp_netif_t *netif)
{
    const NetworkAddress none = { 0 };

    /* esp_netif_dhcpc_start takes the address away without telling lwIP, whose connections would
     * stay. */
    netif_set_addr(esp_netif_get_netif_impl(netif), IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4);
    set_name_server(netif, &none);
    check(esp_netif_dhcpc_start(netif), "esp_netif_dhcpc_start");
}

/* IDF forgets lwIP's name servers when any interface changes its addresses, also those of the other
 * one, which is in use. */
static void restore_name_servers(void)
{
    esp_netif_t *used = esp_netif_get_default_netif();

    if (!esp_netif_is_netif_up(used))
        return;
    for (u8_t i = 0; i < DNS_MAX_SERVERS; i++) {
        esp_netif_dns_info_t info = { 0 };
        ip_addr_t address;

        esp_netif_get_dns_info(used, (esp_netif_dns_type_t)i, &info);
        ip_addr_set_ip4_u32_val(address, info.ip.u_addr.ip4.addr);
        dns_setserver(i, &address);
    }
}

/* With lwIP's lock. */
static void give_name(esp_netif_t *netif)
{
    check(esp_netif_set_hostname(netif, computer_name), "esp_netif_set_hostname");
}

static void update(void *arg)
{
    (void)arg;
    for (int i = 0; i < INTERFACES; i++) {
        if (interfaces[i].netif && interfaces[i].to_apply) {
            if (interfaces[i].is_fixed)
                make_fixed(interfaces[i].netif, &interfaces[i].fixed);
            else
                make_automatic(interfaces[i].netif);
        }
        interfaces[i].to_apply = false;
    }
    restore_name_servers();
    lock(&network_lock);
    if (network_device)
        network_interfaces_changed_event(network_device);
    unlock(&network_lock);
}

/* Applies what is to be applied, and tells the module that something changed. Without the locks. */
static Error update_soon(void)
{
    if (tcpip_callback(update, NULL) == ERR_OK)
        return OK;
    log_error("network", "no memory to update the interfaces");
    return ERROR_NO_MEMORY;
}

/* ---- What IDF tells, in the thread of its events ---- */

/* An interface went up or down, or its address changed. The state is already the new one. */
static void ip_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id == IP_EVENT_NETIF_UP) {
        const ip_event_netif_status_t *status = data;

        LOCK_TCPIP_CORE();
        for (int i = 0; i < INTERFACES; i++) {
            esp_netif_dhcp_status_t dhcp;

            /* IDF forgets that it was fixed when its driver stops it. */
            if (interfaces[i].netif && interfaces[i].netif == status->esp_netif &&
                interfaces[i].is_fixed &&
                esp_netif_dhcpc_get_status(interfaces[i].netif, &dhcp) == ESP_OK &&
                dhcp != ESP_NETIF_DHCP_STOPPED)
                interfaces[i].to_apply = true;
        }
        UNLOCK_TCPIP_CORE();
    }
    update_soon();
}

esp_err_t network_interfaces_init(void)
{
    return esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, ip_event, NULL);
}

/* ---- The calls ---- */

void network_interface_set(NetworkInterfaceNumber which, esp_netif_t *netif)
{
    LOCK_TCPIP_CORE();
    interfaces[which].netif = netif;
    interfaces[which].to_apply = netif && interfaces[which].is_fixed;
    if (netif) {
        esp_netif_set_route_prio(netif, priorities[which]);
        give_name(netif); /* now, before it asks for an address */
    }
    UNLOCK_TCPIP_CORE();
    update_soon();
}

/* With lwIP's lock. */
static void change_name(const char *name)
{
    strcpy(computer_name, name);
    for (int i = 0; i < INTERFACES; i++)
        if (interfaces[i].netif)
            give_name(interfaces[i].netif);
}

Error network_interfaces_set_name(Device *d, const char *name)
{
    (void)d;
    if (strlen(name) > NAME_MAX_LENGTH)
        return ERROR_BAD_REQUEST;
    LOCK_TCPIP_CORE();
    change_name(name);
    UNLOCK_TCPIP_CORE();
    return OK;
}

void network_interfaces_forget(void)
{
    LOCK_TCPIP_CORE();
    change_name(CONFIG_LWIP_LOCAL_HOSTNAME);
    for (int i = 0; i < INTERFACES; i++)
        if (interfaces[i].is_fixed) {
            interfaces[i].is_fixed = false;
            interfaces[i].to_apply = true;
        }
    UNLOCK_TCPIP_CORE();
    update_soon();
}

static NetworkAddress from_idf(esp_ip4_addr_t address)
{
    NetworkAddress a = { 0 };

    memcpy(a.bytes, &address.addr, 4);
    return a;
}

/* What the network gave. Zeros until then. */
static void read_addresses(esp_netif_t *netif, NetworkInterface *out)
{
    esp_netif_ip_info_t info;
    esp_netif_dns_info_t server = { 0 };

    if (esp_netif_get_ip_info(netif, &info) != ESP_OK || info.ip.addr == 0)
        return;
    out->address = from_idf(info.ip);
    out->gateway = from_idf(info.gw);
    out->prefix = (uint8_t)__builtin_popcount(info.netmask.addr);
    if (esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &server) == ESP_OK)
        out->name_server = from_idf(server.ip.u_addr.ip4);
}

Error network_interfaces_list(Device *d, NetworkInterface *list, unsigned size, unsigned *count)
{
    (void)d;
    LOCK_TCPIP_CORE();
    for (unsigned i = 0; i < INTERFACES && i < size; i++) {
        bool connected = esp_netif_is_netif_up(interfaces[i].netif);

        if (interfaces[i].is_fixed) {
            list[i] = interfaces[i].fixed;
        } else {
            list[i] = (NetworkInterface){ .automatic = true };
            if (connected)
                read_addresses(interfaces[i].netif, &list[i]);
        }
        strcpy(list[i].name, names[i]);
        list[i].connected = connected;
    }
    UNLOCK_TCPIP_CORE();
    *count = INTERFACES;
    return OK;
}

/* Only the IPv4 address itself is kept. */
static NetworkAddress kept(const NetworkAddress *a)
{
    NetworkAddress out = { 0 };

    memcpy(out.bytes, a->bytes, 4);
    return out;
}

static bool same_addresses(const NetworkInterface *a, const NetworkInterface *b)
{
    return memcmp(a->address.bytes, b->address.bytes, 4) == 0 &&
           memcmp(a->gateway.bytes, b->gateway.bytes, 4) == 0 &&
           memcmp(a->name_server.bytes, b->name_server.bytes, 4) == 0 && a->prefix == b->prefix;
}

Error network_interfaces_set(Device *d, const NetworkInterface *interface)
{
    NetworkInterface wanted = { 0 };
    bool is_fixed = !interface->automatic, changed;
    int i = 0;

    (void)d;
    while (i < INTERFACES && strncmp(interface->name, names[i], sizeof interface->name) != 0)
        i++;
    if (i == INTERFACES)
        return ERROR_BAD_REQUEST;
    if (is_fixed) {
        if (interface->address.v6 || interface->gateway.v6 || interface->name_server.v6 ||
            interface->prefix > 32)
            return ERROR_BAD_REQUEST;
        wanted.address = kept(&interface->address);
        wanted.gateway = kept(&interface->gateway);
        wanted.name_server = kept(&interface->name_server);
        wanted.prefix = interface->prefix;
    }

    LOCK_TCPIP_CORE();
    changed = interfaces[i].is_fixed != is_fixed ||
              (is_fixed && !same_addresses(&interfaces[i].fixed, &wanted));
    if (changed) {
        interfaces[i].is_fixed = is_fixed;
        interfaces[i].fixed = wanted;
        interfaces[i].to_apply = true;
    }
    UNLOCK_TCPIP_CORE();
    return changed ? update_soon() : OK;
}
