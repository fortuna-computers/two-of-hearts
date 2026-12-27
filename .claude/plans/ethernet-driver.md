# Nano: Ethernet in the OS (5.10f)

Goal: a cable plugged in is found by itself and used, and BOOT opens kshell whenever there is none. After 2.8b and 5.10c. Andre must be there to plug and to press.

Decisions: `modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)"; DECISIONS "Ethernet driver in the tests" (IDF's generic one, unless 2.8a showed otherwise). Take the settings that 2.8a and 2.8b ended with: `bringup/eth`, `design.md` "Network".

## The pin

GPIO 35 is Ethernet's TXD1 and BOOT. Read in IDF, not tried: `esp_eth_mac_new_esp32` gives the pin to Ethernet at once, and only the MAC's `del()` gives it back (`esp_eth_mac_esp.c`). The PHY finds a cable by itself, with its own oscillator and lines, and tells it over MDIO (GPIO 31, 52); TXD1 only matters while something is sent.

**Try this first, with Andre:** everything installed and started, then the pin given back to the button (`gpio_config` as in `button.c`). Is a cable still noticed? Does the pin read high, and low when BOOT is pressed? Then the pin back to Ethernet (`emac_esp_iomux_init_rmii` in `esp_private/eth_mac_esp_gpio.h`, or the function of that one pin) when the link is up: does data flow? 10 times plugged and unplugged.

If it doesn't work, second way: with no cable, no Ethernet driver at all, only our own reading of the PHY's register 1 over MDIO every second, and the driver installed when the link comes. If that fails too, stop and report to Andre.

## Code

- `platform/nano/ethernet.c`: a driver `ethernet` (`DEVICE_NONE`), which uses nothing; modules see only the interface `ethernet` of `network`. Its `start` makes the MAC, PHY and netif, gives the netif to `network_interface_set(NETWORK_ETHERNET, ...)`, and returns without waiting for a link. A PHY that doesn't answer: `ERROR_NO_ANSWER`.
- `button.c`: `button_set_on(bool)`. Off before Ethernet takes the pin; on after it gave it back, and only then does an edge count: a press in progress is forgotten. Its comment on 5.10 goes.
- Link up: button off, pin to Ethernet, then the netif is told. Link down: the reverse. IDF looks at the link every 2 s: with a cable just pulled, BOOT works up to 2 s later.
- `stop`: all deleted, the button on. A restart of the computer needs the same, or BOOT held at a reset could be read wrong.
- A kernel crash with a cable in: kshell opens by itself, so BOOT isn't needed.
- Values: `link`, `speed` (Mbit/s), `full_duplex`, `button` (who has the pin).
- All on core 0, as in 2.8a.

## Tests

- `test/nano/ethernet.c`, `fresh`: without a cable, start, the button's function has the pin, restart 5 times with the same internal RAM. It passes with a cable too, and then checks the link.
- By hand, with Andre, `ethernet:cable`, with instructions in the log: BOOT opens kshell; plug the cable: an address from the router; `do ethernet restart`; Wi-Fi joined and a connection open over it: it goes on, and a new one uses Ethernet; pull the cable: that one breaks, a new one goes over Wi-Fi, BOOT opens kshell again. Three times.
- `make nano-speed` over the cable (an option for the interface), straight to the Pi as in 2.8a or through the router: report only.
- All of the board's tests, `make test-all`.

## Documents

- `doc/internals/nano.md` "Network", "Kshell" (BOOT works with no cable in), `doc/user/kshell.md`: with a cable in, don't press BOOT.
- `design.md` "Kshell" and "Hardware", `pinout.md`: "while Ethernet runs" becomes "while a cable is in". `drivers.md`, Code map.
