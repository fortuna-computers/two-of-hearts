/* What the drivers of the Nano's interfaces, Wi-Fi and Ethernet, tell the driver `network`. */
#ifndef NANO_NETWORK_H
#define NANO_NETWORK_H

#include "esp_netif.h"

typedef enum { NETWORK_ETHERNET, NETWORK_WIFI } NetworkInterfaceNumber;

/* The interface exists from now on, or not any more (NULL): before esp_netif_destroy. Its driver
 * calls it, never with lwIP's lock. */
void network_interface_set(NetworkInterfaceNumber which, esp_netif_t *netif);

#endif
