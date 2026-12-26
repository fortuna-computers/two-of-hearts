/* The button BOOT opens kshell. It has the same pin as a line of the Ethernet chip: that driver
 * (5.10) must turn this off while it runs, and on again when it stops. */
#include "driver/gpio.h"
#include "kernel.h"
#include "nano.h"
#include "platform.h"

#define BOOT_PIN GPIO_NUM_35 /* low while pressed */

/* The cable's chip also pulls the pin for a moment when a program on the PC opens the port, so a
 * press counts only on release, if it was long enough. That also leaves out the bounces. */
#define PRESS_US 20000

static void pin_changed(void *arg)
{
    static bool pressed;
    static uint64_t since_us;

    (void)arg;
    if (gpio_get_level(BOOT_PIN) == 0) {
        if (!pressed)
            since_us = time_now_us();
        pressed = true;
    } else if (pressed) {
        pressed = false;
        if (time_now_us() - since_us >= PRESS_US)
            kshell_ask();
    }
}

void button_init(void)
{
    const gpio_config_t pin = {
        .pin_bit_mask = 1ull << BOOT_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };

    ESP_ERROR_CHECK(gpio_config(&pin));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(BOOT_PIN, pin_changed, NULL));
}
