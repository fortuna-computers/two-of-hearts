# Nano: names, ping and interfaces (5.10c)

Goal: the rest of `network.h` on the Nano, except `find_name`. After 5.10b (done: `platform/nano/network_internal.h`, `doc/internals/nano.md` "Network"), whose locks and files it uses.

Decisions: `modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)". lwIP facts were read in IDF 6.1's source, not tried.

## Names: `platform/nano/network-names.c`

- `dns_gethostbyname_addrtype_n`, IPv4 only; `CONFIG_LWIP_DNS_MAX_HOST_IP=8`. It answers at once (`ERR_OK`) for addresses written as names, `localhost` and what it remembers. The event must still come from another thread than the caller's: send it through `tcpip_callback`.
- 4 searches at once (`DNS_TABLE_SIZE`), in fixed places; more is `ERROR_NO_MEMORY`. lwIP can't give a search up, so `cancel` marks it, and its place is free only when lwIP answers. The callback gets the place and a number, so that an old answer finds nothing.
- lwIP doesn't say why a search failed: `ERROR_NETWORK_UNREACHABLE` if no interface is connected or has a name server, otherwise `ERROR_NETWORK_NOT_FOUND`. So a name server that doesn't answer counts as "not found" too.
- `find_name` stays NULL: lwIP can't do it.

## Ping: `platform/nano/network-ping.c`

- One `raw_pcb` (ICMP) for each ping, in the list of connections as `ping`, as in the emulator. Up to 1472 bytes.
- Identifier and sequence number tell whose answer it is. The callback eats only our own `ICMP_ER`; on `127.0.0.1` it also sees the request itself.
- `ICMP_DUR` with our packet inside: `ERROR_NETWORK_UNREACHABLE`. `ERR_RTE` at sending: the same, as the call's error.
- `cancel` also ends pings.

## Interfaces: `platform/nano/network-interfaces.c`

- Two, always listed: `ethernet`, `wifi`. For the drivers above, in `platform/nano/network.h`:

```c
typedef enum { NETWORK_ETHERNET, NETWORK_WIFI } NetworkInterfaceNumber;

/* The interface exists from now on, or not any more (NULL). Its driver calls it. */
void network_interface_set(NetworkInterfaceNumber which, esp_netif_t *netif);
```

- `connected`: the link is up (`esp_netif_is_netif_up`). The addresses are zeros until the network gives them, and when disconnected.
- `network_interfaces_changed_event` comes from the handlers of `IP_EVENT` and of `ETH_EVENT`/`WIFI_EVENT` connected and disconnected. Register after `esp_netif`'s own handlers, so that the state is already the new one; if the order can't be had, read the state in a `tcpip_callback`.
- `set_interface`: fixed is `esp_netif_dhcpc_stop`, `esp_netif_set_ip_info`, `esp_netif_set_dns_info`; automatic is `esp_netif_dhcpc_start`. It is remembered while the driver runs, and applied again when the interface comes back.
- With both connected, Ethernet: `esp_netif_set_route_prio`, above the 100 of Wi-Fi (IDF's default for Ethernet is 50). Its name servers with it: `CONFIG_ESP_NETIF_SET_DNS_PER_DEFAULT_NETIF=y`.
- Open connections stay on their own interface (`ip4_route_src_hook` of IDF finds it by the source address), and break when it loses its address: lwIP aborts them (`tcp_netif_ip_addr_changed`), which arrives at our `err` callback. That also happens when the address only changes.

## Tests

- `test/kernel/network-names.c`, from the cases of `test/pc/network-names.c` that need no Linux: `localhost`, addresses as names, wrong names, giving up, ping of `127.0.0.1` with several sizes, two pings at once, the list of interfaces. For both; `network-names`, `fresh`.
- `test/nano/interfaces.c`: a fake `esp_netif`, with a driver that throws the packets away, stands for `wifi`: up, fixed address, down. The events, the list, a connection that breaks when it goes down (connect through it to an address in its network fails with "unreachable" only after lwIP's time: check only that it breaks at once at the down), and with a second one as `ethernet`, which is used.
- All of the board's tests, `make test-all`.

## Documents

`doc/internals/nano.md` "Network"; `drivers.md`, Code map.
