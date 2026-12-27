#include "usb_port.h"

#include <stdatomic.h>
#include <stdio.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/usb_dwc_ll.h"
#include "soc/usb_utmi_struct.h"
#include "usb/usb_host.h"

#define CORE 0                      // see set_bit()
#define TASK_PRIORITY 5
#define TASK_STACK 4096
#define CHECK_US (10 * 1000)        // the library waits 250 ms from a connection to its reset
#define MAX_ADDRESS 127

static usb_host_client_handle_t client;
static bool present[MAX_ADDRESS + 1];       // the devices, without the hubs, which clients don't see
static atomic_int present_count;
static atomic_int bit_losses;

static const char *const speeds[] = {"low speed", "full speed", "high speed"};

// The library changes the same register, in its interrupt and in its tasks. They all run on this
// core, so with interrupts off nothing can come between the reading and the writing.
// True if the bit was already there.
static bool set_bit(void)
{
    static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    usb_dwc_dev_t *controller = USB_DWC_LL_GET_HW(0);
    portENTER_CRITICAL(&lock);
    const bool was_set = controller->hcfg_reg.fslssupp;
    if (!was_set)
        usb_dwc_ll_hcfg_set_fsls_supp_only(controller);
    portEXIT_CRITICAL(&lock);
    return was_set;
}

// A low-speed device behind a full-speed hub needs a preamble before each packet, which the port's
// transceiver sends only with this bit. IDF 6.1.1 never sets it, and such devices then fail at
// their first request (https://github.com/espressif/esp-usb/issues/689).
static void allow_preambles(void)
{
    USB_UTMI.fc_06.pre_hphy_lsie = 1;
}

static void check_bit(void *unused)
{
    if (!set_bit())
        printf("the full-speed bit was lost and set again (%d)\n",
               atomic_fetch_add(&bit_losses, 1) + 1);
}

static void print_device(usb_device_handle_t device)
{
    usb_device_info_t info;
    const usb_device_desc_t *descriptor;
    if (usb_host_device_info(device, &info) != ESP_OK ||
        usb_host_get_device_descriptor(device, &descriptor) != ESP_OK) {
        printf("(no information)\n");
        return;
    }
    printf("address %d, %04x:%04x, \"", info.dev_addr, descriptor->idVendor, descriptor->idProduct);
    if (info.str_desc_product) {
        const int length = (info.str_desc_product->bLength - 2) / 2;
        for (int i = 0; i < length; i++) {
            const uint16_t letter = info.str_desc_product->wData[i];
            putchar(letter >= ' ' && letter < 0x7F ? letter : '?');
        }
    }
    printf("\", %s", speeds[info.speed]);
    // The library leaves the parent's handle empty, so the hub's own name can't be told from here.
    if (info.parent.port_num)
        printf(", on the hub's port %d\n", info.parent.port_num);
    else
        printf(", straight in the port\n");
}

static void on_new_device(uint8_t address)
{
    if (!present[address]) {
        present[address] = true;
        atomic_fetch_add(&present_count, 1);
    }
    usb_device_handle_t device;
    const esp_err_t error = usb_host_device_open(client, address, &device);
    if (error != ESP_OK) {
        printf("new device, but opening it failed: %s\n", esp_err_to_name(error));
        return;
    }
    printf("new device: ");
    print_device(device);
    usb_host_device_close(client, device);
}

static void on_removed(uint8_t address)
{
    if (!present[address])
        return;
    present[address] = false;
    atomic_fetch_sub(&present_count, 1);
    printf("device gone: address %d\n", address);
}

static void on_client_event(const usb_host_client_event_msg_t *event, void *unused)
{
    if (event->event == USB_HOST_CLIENT_EVENT_NEW_DEV)
        on_new_device(event->new_dev.address);
    else if (event->event == USB_HOST_CLIENT_EVENT_DEV_REMOVED)
        on_removed(event->dev_removed.address);
}

static void library_task(void *unused)
{
    for (;;) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

static void client_task(void *unused)
{
    for (;;)
        usb_host_client_handle_events(client, portMAX_DELAY);
}

static bool worked(const char *what, esp_err_t error)
{
    if (error != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(error));
    return error == ESP_OK;
}

static bool start_task(TaskFunction_t task, const char *name)
{
    if (xTaskCreatePinnedToCore(task, name, TASK_STACK, NULL, TASK_PRIORITY, NULL, CORE) == pdPASS)
        return true;
    printf("FAILED: no memory for the task %s\n", name);
    return false;
}

bool usb_port_start(void)
{
    if (xPortGetCoreID() != CORE) {
        printf("FAILED: the USB port must be started on core %d\n", CORE);
        return false;
    }
    // Without power until the bit is set. The library's own option for this, fsls_only, needs a
    // later IDF than 6.1.1.
    const usb_host_config_t library = {.root_port_unpowered = true};
    const usb_host_client_config_t client_config = {
        .max_num_event_msg = 8,
        .flags.notify_dev_removed = true,
        .async.client_event_callback = on_client_event,
    };
    const esp_timer_create_args_t timer_config = {.callback = check_bit, .name = "speed bit"};
    esp_timer_handle_t timer;
    if (!worked("usb_host_install", usb_host_install(&library)) ||
        !worked("usb_host_client_register", usb_host_client_register(&client_config, &client)) ||
        !worked("the timer", esp_timer_create(&timer_config, &timer)) ||
        !start_task(library_task, "usb library") || !start_task(client_task, "usb devices"))
        return false;
    set_bit();
    allow_preambles();
    return worked("the timer", esp_timer_start_periodic(timer, CHECK_US)) &&
           worked("the port's power", usb_host_lib_set_root_port_power(true));
}

int usb_port_devices(void)
{
    usb_host_lib_info_t info;
    return usb_host_lib_info(&info) == ESP_OK ? info.num_devices : 0;
}

int usb_port_hubs(void)
{
    return usb_port_devices() - atomic_load(&present_count);
}

int usb_port_bit_losses(void)
{
    return atomic_load(&bit_losses);
}
