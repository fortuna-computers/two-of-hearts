#include "net.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#define PHY_RESET_GPIO 51

#define LINK_TIMEOUT_MS 10000
#define STOP_TIMEOUT_MS 5000

#define LINK_GOOD BIT0
#define LINK_BAD BIT1 // up, but not at full speed
#define STOPPED BIT2

static EventGroupHandle_t events;

// All NULL while stopped.
static esp_netif_t *netif;
static esp_eth_mac_t *mac;
static esp_eth_phy_t *phy;
static esp_eth_handle_t driver;
static esp_eth_netif_glue_handle_t glue;

static bool ok(const char *call, esp_err_t err)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s (0x%x)\n", call, esp_err_to_name(err), err);
    return err == ESP_OK;
}

static void on_link_up(void)
{
    eth_speed_t speed = ETH_SPEED_10M;
    eth_duplex_t duplex = ETH_DUPLEX_HALF;
    if (!ok("reading the speed", esp_eth_ioctl(driver, ETH_CMD_G_SPEED, &speed)) ||
        !ok("reading the duplex", esp_eth_ioctl(driver, ETH_CMD_G_DUPLEX_MODE, &duplex)))
        return;
    printf("LINK up, %s Mbit/s, %s duplex\n", speed == ETH_SPEED_100M ? "100" : "10",
           duplex == ETH_DUPLEX_FULL ? "full" : "half");
    const bool good = speed == ETH_SPEED_100M && duplex == ETH_DUPLEX_FULL;
    xEventGroupSetBits(events, good ? LINK_GOOD : LINK_BAD);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == ETHERNET_EVENT_CONNECTED) {
        on_link_up();
    } else if (id == ETHERNET_EVENT_DISCONNECTED) {
        printf("LINK down\n");
        xEventGroupClearBits(events, LINK_GOOD | LINK_BAD);
    } else if (id == ETHERNET_EVENT_STOP) {
        xEventGroupSetBits(events, STOPPED);
    }
}

static const int32_t watched[] = {ETHERNET_EVENT_CONNECTED, ETHERNET_EVENT_DISCONNECTED,
                                  ETHERNET_EVENT_STOP};
#define WATCHED_COUNT (sizeof(watched) / sizeof(watched[0]))

static bool read_register(uint32_t address, uint32_t *value)
{
    esp_eth_phy_reg_rw_data_t access = {.reg_addr = address, .reg_value_p = value};
    return ok("reading a register of the PHY", esp_eth_ioctl(driver, ETH_CMD_READ_PHY_REG, &access));
}

static bool print_registers(uint32_t first)
{
    uint32_t values[2];
    if (!read_register(first, &values[0]) || !read_register(first + 1, &values[1]))
        return false;
    printf("PHY registers %" PRIu32 " and %" PRIu32 ": 0x%04" PRIx32 " 0x%04" PRIx32 "\n", first,
           first + 1, values[0], values[1]);
    return true;
}

static bool print_hardware(void)
{
    uint32_t address;
    uint8_t own[6];
    if (!ok("reading the PHY's address", esp_eth_ioctl(driver, ETH_CMD_G_PHY_ADDR, &address)) ||
        !ok("reading the MAC address", esp_eth_ioctl(driver, ETH_CMD_G_MAC_ADDR, own)))
        return false;
    printf("PHY at address %" PRIu32 "; MAC address " MACSTR "\n", address, MAC2STR(own));
    return print_registers(2); // who made it
}

static bool prepare_once(void)
{
    if (events != NULL)
        return true;
    if (!ok("event loop", esp_event_loop_create_default()) || !ok("netif", esp_netif_init()))
        return false;
    events = xEventGroupCreate();
    if (events == NULL)
        printf("FAILED: no memory for the events\n");
    return events != NULL;
}

static bool install_driver(void)
{
    // IDF's pins for the P4 are the Nano's, except the PHY's reset.
    const eth_esp32_emac_config_t pins = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    mac_config.flags |= ETH_MAC_FLAG_PIN_TO_CORE;
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.reset_gpio_num = PHY_RESET_GPIO;

    mac = esp_eth_mac_new_esp32(&pins, &mac_config);
    phy = esp_eth_phy_new_generic(&phy_config);
    if (mac == NULL || phy == NULL) {
        printf("FAILED: creating the MAC or the PHY\n");
        return false;
    }
    const esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    return ok("esp_eth_driver_install", esp_eth_driver_install(&config, &driver));
}

static bool create_netif(void)
{
    const esp_netif_config_t config = ESP_NETIF_DEFAULT_ETH();
    netif = esp_netif_new(&config);
    glue = esp_eth_new_netif_glue(driver);
    if (netif == NULL || glue == NULL) {
        printf("FAILED: creating the netif\n");
        return false;
    }
    const esp_netif_ip_info_t address = {
        .ip.addr = esp_ip4addr_aton(NET_ADDRESS),
        .netmask.addr = esp_ip4addr_aton("255.255.255.0"),
    };
    return ok("esp_netif_attach", esp_netif_attach(netif, glue)) &&
           ok("stopping the DHCP client", esp_netif_dhcpc_stop(netif)) &&
           ok("setting the address", esp_netif_set_ip_info(netif, &address));
}

// Each time after the glue, whose handlers must run before ours: when STOPPED is set, they are done.
static bool watch_events(void)
{
    for (int i = 0; i < WATCHED_COUNT; i++) {
        if (!ok("event handler", esp_event_handler_register(ETH_EVENT, watched[i], on_event, NULL)))
            return false;
    }
    return true;
}

bool net_start(void)
{
    if (!prepare_once())
        return false;
    xEventGroupClearBits(events, LINK_GOOD | LINK_BAD | STOPPED);
    return install_driver() && print_hardware() && create_netif() && watch_events() &&
           ok("esp_eth_start", esp_eth_start(driver));
}

bool net_wait_link(void)
{
    const EventBits_t bits = xEventGroupWaitBits(events, LINK_GOOD | LINK_BAD, pdFALSE, pdFALSE,
                                                 pdMS_TO_TICKS(LINK_TIMEOUT_MS));
    if (bits & LINK_GOOD)
        return true;
    if (bits & LINK_BAD)
        printf("FAILED: the link must be 100 Mbit/s, full duplex\n");
    else
        printf("FAILED: no link within %d s. Is the cable plugged in at both ends?\n",
               LINK_TIMEOUT_MS / 1000);
    print_registers(0); // control and status: is auto-negotiation on?
    return false;
}

bool net_stop(void)
{
    if (!ok("esp_eth_stop", esp_eth_stop(driver)))
        return false;
    if (!(xEventGroupWaitBits(events, STOPPED, pdFALSE, pdFALSE, pdMS_TO_TICKS(STOP_TIMEOUT_MS)) &
          STOPPED)) {
        printf("FAILED: Ethernet didn't stop within %d s\n", STOP_TIMEOUT_MS / 1000);
        return false;
    }
    for (int i = 0; i < WATCHED_COUNT; i++) {
        if (!ok("removing a handler", esp_event_handler_unregister(ETH_EVENT, watched[i], on_event)))
            return false;
    }
    if (!ok("esp_eth_del_netif_glue", esp_eth_del_netif_glue(glue)) ||
        !ok("esp_eth_driver_uninstall", esp_eth_driver_uninstall(driver)) ||
        !ok("deleting the PHY", phy->del(phy)) ||
        // Only this gives the pins back.
        !ok("deleting the MAC", mac->del(mac)))
        return false;
    esp_netif_destroy(netif);
    netif = NULL;
    mac = NULL;
    phy = NULL;
    driver = NULL;
    glue = NULL;
    return true;
}
