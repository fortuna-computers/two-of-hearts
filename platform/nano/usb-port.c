/* The USB-A port: Espressif's USB host library, kept at full speed (12 Mbit/s), because behind a
 * faster hub it refuses keyboards and mice. */
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "hal/usb_dwc_ll.h"
#include "log.h"
#include "platform.h"
#include "soc/usb_utmi_struct.h"
#include "usb.h"
#include "usb/usb_host.h"

#define STACK 8192
#define CHECK_US (10 * 1000) /* the library waits 250 ms from a connection to its reset */
#define POLL_MS 10
/* While the library adds a device, its events come closer together than this. */
#define QUIET_MS 100
#define QUIET_LIMIT_US (1500 * 1000)

atomic_uint usb_devices, usb_speed_bit_lost;

/* What there is to undo. */
static bool installed, powered;
static esp_timer_handle_t timer;

static atomic_bool library_running; /* its thread */
static atomic_bool library_ends;    /* it must end */
static atomic_bool powering_off;    /* it must switch the port off, and then sets this to false */
static atomic_bool all_free;        /* the library has let go of every device */

Error usb_error(const char *what, int esp_error)
{
    if (esp_error == ESP_OK)
        return OK;
    log_error("usb", "%s: %s", what, esp_err_to_name(esp_error));
    return esp_error == ESP_ERR_NO_MEM ? ERROR_NO_MEMORY : ERROR_NO_ANSWER;
}

bool usb_wait_end(const atomic_bool *running, uint64_t deadline_us)
{
    while (atomic_load(running)) {
        if (time_now_us() > deadline_us)
            return false;
        thread_sleep(POLL_MS);
    }
    return true;
}

/* ---- The two bits ---- */

/* The library changes the same register, in its interrupt and in its threads. They are all on this
 * core, so with interrupts off nothing comes between the reading and the writing. The library's
 * own option for this, fsls_only, needs a later IDF than 6.1.1. True: it was already set. */
static bool set_speed_bit(void)
{
    static portMUX_TYPE spinlock = portMUX_INITIALIZER_UNLOCKED;
    usb_dwc_dev_t *controller = USB_DWC_LL_GET_HW(0);

    portENTER_CRITICAL(&spinlock);
    bool was_set = controller->hcfg_reg.fslssupp;
    if (!was_set)
        usb_dwc_ll_hcfg_set_fsls_supp_only(controller);
    portEXIT_CRITICAL(&spinlock);
    return was_set;
}

/* The library clears it when the device in the port itself leaves. */
static void check_speed_bit(void *unused)
{
    (void)unused;
    if (!set_speed_bit())
        atomic_fetch_add(&usb_speed_bit_lost, 1);
}

/* A low-speed device behind a full-speed hub needs a preamble before each packet, which the port's
 * transceiver sends only with this bit. IDF never sets it, and such devices then fail at their
 * first request (https://github.com/espressif/esp-usb/issues/689). */
static void allow_preambles(void)
{
    USB_UTMI.fc_06.pre_hphy_lsie = 1;
}

/* ---- The library's thread ---- */

/* False if none came in this time. */
static bool handle_events(uint32_t ticks)
{
    uint32_t flags = 0;
    usb_host_lib_info_t info;

    bool any = usb_host_lib_handle_events(ticks, &flags) != ESP_ERR_TIMEOUT;
    if (flags & USB_HOST_LIB_EVENT_FLAGS_ALL_FREE)
        atomic_store(&all_free, true);
    if (usb_host_lib_info(&info) == ESP_OK)
        atomic_store(&usb_devices, (unsigned)info.num_devices);
    return any;
}

/* In the library's thread, and when it has nothing to do, because of two faults of the library:
 * - from another thread this could come while it handles a connection, for 250 ms, and then it
 *   forgets this and powers the port again;
 * - if a hub leaves while a device behind it is being added, an assert of the library may crash the
 *   kernel (device_release_port in ext_hub.c). Pulling the hub out at that moment still can. */
static void power_off(void)
{
    uint64_t limit_us = time_now_us() + QUIET_LIMIT_US;

    while (handle_events(pdMS_TO_TICKS(QUIET_MS)) && time_now_us() < limit_us)
        ;
    ESP_ERROR_CHECK(usb_host_lib_set_root_port_power(false));
}

static void run_library(void *unused)
{
    (void)unused;
    while (!atomic_load(&library_ends)) {
        handle_events(portMAX_DELAY);
        if (atomic_load(&powering_off)) {
            power_off();
            atomic_store(&powering_off, false);
        }
    }
    atomic_store(&library_running, false);
}

/* ---- Start and stop ---- */

Error usb_port_install(void)
{
    const usb_host_config_t config = { .root_port_unpowered = true };
    Error e = usb_error("usb_host_install", usb_host_install(&config));

    if (e != OK)
        return e;
    installed = true;
    atomic_store(&library_ends, false);
    atomic_store(&library_running, true);
    if (thread_create("usb-library", run_library, NULL, STACK, PRIORITY_NORMAL))
        return OK;
    atomic_store(&library_running, false);
    return ERROR_NO_MEMORY;
}

Error usb_port_power_on(void)
{
    const esp_timer_create_args_t config = { .callback = check_speed_bit, .name = "usb speed" };
    Error e = usb_error("the timer", esp_timer_create(&config, &timer));

    if (e != OK) {
        timer = NULL;
        return e;
    }
    set_speed_bit();
    allow_preambles();
    e = usb_error("the timer", esp_timer_start_periodic(timer, CHECK_US));
    if (e == OK)
        e = usb_error("the port's power", usb_host_lib_set_root_port_power(true));
    powered = e == OK;
    return e;
}

const char *usb_port_power_off(uint64_t deadline_us)
{
    if (timer) {
        esp_timer_stop(timer); /* refuses if it never started */
        ESP_ERROR_CHECK(esp_timer_delete(timer));
        timer = NULL;
    }
    if (!powered)
        return NULL;
    atomic_store(&powering_off, true);
    usb_host_lib_unblock();
    if (!usb_wait_end(&powering_off, deadline_us))
        return "switching the port off";
    powered = false;
    return NULL;
}

/* Without looking at this first, usb_host_uninstall would crash the kernel. */
static bool wait_no_devices(uint64_t deadline_us)
{
    while (atomic_load(&usb_devices) > 0) {
        if (time_now_us() > deadline_us)
            return false;
        thread_sleep(POLL_MS);
    }
    return true;
}

const char *usb_port_uninstall(uint64_t deadline_us)
{
    if (!installed)
        return NULL;

    atomic_store(&all_free, false);
    if (usb_host_device_free_all() == ESP_ERR_NOT_FINISHED)
        while (!atomic_load(&all_free)) {
            if (time_now_us() > deadline_us)
                return "freeing the devices";
            thread_sleep(POLL_MS);
        }
    if (!wait_no_devices(deadline_us))
        return "forgetting the devices";

    atomic_store(&library_ends, true);
    usb_host_lib_unblock();
    if (!usb_wait_end(&library_running, deadline_us))
        return "ending the library's thread";

    /* It refuses while something is left to handle, which that thread may not have seen. */
    while (usb_host_uninstall() != ESP_OK) {
        if (time_now_us() > deadline_us)
            return "removing the library";
        handle_events(0);
        thread_sleep(POLL_MS);
    }
    installed = false;
    return NULL;
}
