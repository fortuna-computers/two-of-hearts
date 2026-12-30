/* The I2C bus: the codec, the monitor's EDID and whatever is on the Qwiic connector.
 * Full description: doc/internals/nano.md "The I2C bus" */
#include "devices/i2c.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_rom_sys.h"
#include "log.h"
#include "nano.h"
#include "platform.h"

#define HERTZ 100000
#define BYTE_US 90 /* 9 clocks, with the acknowledge */
#define CLOCKS_PER_BYTE 9
#define SETTLE_US 100
#define CLOCK_WAIT_US 20000 /* for a chip that holds SCL low */
#define SPARE_MS 50         /* beyond the time that the bytes take, before IDF gives up */
#define LATE_US 10000       /* a refused byte is known at once; what fails later was a timeout */

#define MONITOR_ADDRESS 0x50 /* its description, the EDID */

#define ADDRESS_MAX 0x7F
/* The addresses outside these are reserved. */
#define SCAN_FIRST 0x08
#define SCAN_LAST 0x77

typedef struct {
    gpio_num_t gpio;
    const char *name;
} Line;

static const Line sda = { GPIO_NUM_7, "SDA" };
static const Line scl = { GPIO_NUM_8, "SCL" };

static Lock bus_lock; /* covers the bus and both handles: one exchange at a time */
static i2c_master_bus_handle_t bus; /* NULL while the driver is stopped */
static i2c_master_dev_handle_t chip; /* one for all: its address changes */

/* ---- The lines, as plain pins ---- */

static bool is_low(Line line)
{
    return gpio_get_level(line.gpio) == 0;
}

static void set_mode(Line line, gpio_mode_t mode)
{
    ESP_ERROR_CHECK(gpio_reset_pin(line.gpio));
    ESP_ERROR_CHECK(gpio_set_pull_mode(line.gpio, GPIO_FLOATING));
    ESP_ERROR_CHECK(gpio_set_level(line.gpio, 1));
    ESP_ERROR_CHECK(gpio_set_direction(line.gpio, mode));
}

static void set_modes(gpio_mode_t mode)
{
    set_mode(sda, mode);
    set_mode(scl, mode);
}

static void drive(Line line, int level)
{
    ESP_ERROR_CHECK(gpio_set_level(line.gpio, level));
    esp_rom_delay_us(SETTLE_US);
}

/* A chip that was interrupted in the middle of a reading, by a reset of ours, waits for the rest of
 * its clocks, maybe with SDA low. Nine clocks finish its byte without an acknowledge, and the stop
 * ends the reading. */
static void free_lines(void)
{
    set_modes(GPIO_MODE_INPUT_OUTPUT_OD);
    esp_rom_delay_us(SETTLE_US);
    bool was_held = is_low(sda);

    for (int i = 0; i < CLOCKS_PER_BYTE; i++) {
        drive(scl, 0);
        drive(scl, 1);
    }
    drive(scl, 0);
    drive(sda, 0);
    drive(scl, 1);
    drive(sda, 1);
    if (was_held && !is_low(sda))
        log_info("i2c_bus", "a chip held SDA low: freed");
}

static bool is_free(Line line)
{
    if (!is_low(line))
        return true;
    log_error("i2c_bus", "%s (GPIO %d) is held low: a chip, the monitor or its cable", line.name,
              line.gpio);
    return false;
}

/* ---- Exchanges ---- */

static esp_err_t transfer(uint8_t address, const void *out, size_t out_size, void *in,
                          size_t in_size, int limit_ms)
{
    ESP_ERROR_CHECK(i2c_master_device_change_address(chip, address, limit_ms));
    if (in_size == 0)
        return i2c_master_transmit(chip, out, out_size, limit_ms);
    if (out_size == 0)
        return i2c_master_receive(chip, in, in_size, limit_ms);
    return i2c_master_transmit_receive(chip, out, out_size, in, in_size, limit_ms);
}

/* With the lock held and the bus there. */
static Error exchange_now(uint8_t address, const void *out, size_t out_size, void *in,
                          size_t in_size)
{
    bool only_asks = out_size == 0 && in_size == 0;
    uint32_t bytes_us = (uint32_t)(out_size + in_size) * BYTE_US;
    uint64_t start_us = time_now_us();
    esp_err_t e = only_asks ? i2c_master_probe(bus, address, SPARE_MS)
                            : transfer(address, out, out_size, in, in_size,
                                       (int)(bytes_us / 1000) + SPARE_MS);
    if (e == ESP_OK)
        return OK;

    bool late = time_now_us() - start_us > bytes_us + LATE_US;
    bool sda_low = is_low(sda), scl_low = is_low(scl);
    if (!late && !sda_low && !scl_low) {
        /* A transfer gives the same error for a refused byte and for a timeout; this doesn't. */
        if (!only_asks)
            e = i2c_master_probe(bus, address, SPARE_MS);
        if (e != ESP_ERR_TIMEOUT)
            return ERROR_I2C_NOBODY;
    }
    log_error("i2c_bus", "no answer in an exchange with 0x%02x: SDA %s, SCL %s", address,
              sda_low ? "low" : "high", scl_low ? "low" : "high");
    return ERROR_NO_ANSWER;
}

Error i2c_bus_exchange(uint8_t address, const void *out, size_t out_size, void *in, size_t in_size)
{
    if (address > ADDRESS_MAX || out_size > I2C_SIZE_MAX || in_size > I2C_SIZE_MAX)
        return ERROR_BAD_REQUEST;
    lock(&bus_lock);
    Error e = bus ? exchange_now(address, out, out_size, in, in_size) : ERROR_GONE;
    unlock(&bus_lock);
    return e;
}

static Error exchange(Device *d, uint8_t address, const void *out, size_t out_size, void *in,
                      size_t in_size)
{
    (void)d;
    return i2c_bus_exchange(address, out, out_size, in, in_size);
}

/* ---- The action scan ---- */

static Error scan(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    uint8_t found[SCAN_LAST - SCAN_FIRST + 1];
    size_t count = 0, length = 0;

    (void)part;
    (void)arguments;
    for (uint8_t address = SCAN_FIRST; address <= SCAN_LAST; address++) {
        Error e = i2c_bus_exchange(address, NULL, 0, NULL, 0);
        if (e == OK)
            found[count++] = address;
        else if (e != ERROR_I2C_NOBODY)
            return e;
    }
    if (count == 0)
        snprintf(answer, size, "nobody");
    for (size_t i = 0; i < count; i++) {
        size_t left = length < size ? size - length : 0;
        length += (size_t)snprintf(left ? answer + length : NULL, left, "%s0x%02x",
                                   i ? " " : "", found[i]);
    }
    if (length >= size) /* cut */
        for (size_t i = 0; i < count; i++)
            log_info("i2c_bus", "0x%02x answers", found[i]);
    return OK;
}

/* ---- Start and stop ---- */

void i2c_bus_init(void)
{
    lock_init(&bus_lock);
}

/* With the lock held. Leaves nothing behind if it fails. */
static Error open_bus(void)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = sda.gpio,
        .scl_io_num = scl.gpio,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
    };
    const i2c_device_config_t chip_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SCAN_FIRST, /* each exchange sets its own */
        .scl_speed_hz = HERTZ,
        .scl_wait_us = CLOCK_WAIT_US,
    };

    free_lines();
    bool sda_free = is_free(sda), scl_free = is_free(scl);
    if (!sda_free || !scl_free)
        return ERROR_NO_ANSWER;

    esp_err_t e = i2c_new_master_bus(&bus_config, &bus);
    if (e == ESP_OK) {
        e = i2c_master_bus_add_device(bus, &chip_config, &chip);
        if (e != ESP_OK)
            ESP_ERROR_CHECK(i2c_del_master_bus(bus));
    }
    if (e == ESP_OK)
        return OK;
    bus = NULL;
    log_error("i2c_bus", "cannot open the bus: %s", esp_err_to_name(e));
    return e == ESP_ERR_NO_MEM ? ERROR_NO_MEMORY : ERROR_NO_ANSWER;
}

static void stop(void)
{
    lock(&bus_lock);
    if (bus) {
        ESP_ERROR_CHECK(i2c_master_bus_rm_device(chip));
        ESP_ERROR_CHECK(i2c_del_master_bus(bus));
        bus = NULL;
    }
    set_modes(GPIO_MODE_INPUT);
    unlock(&bus_lock);
}

static Error start(void)
{
    lock(&bus_lock);
    Error e = open_bus();
    unlock(&bus_lock);

    /* Without the lock: the module may use the bus at once. */
    if (e == OK && !device_add(&i2c_bus_driver.common, "I2C bus", NULL))
        e = ERROR_NO_MEMORY;
    if (e != OK)
        stop();
    return e;
}

static const Action actions[] = {
    { "scan", .run = scan, .help = "lists the addresses that answer" },
    { 0 },
};

static const uint8_t own_chips[] = { CODEC_ADDRESS, MONITOR_ADDRESS, 0 };

I2cDriver i2c_bus_driver = {
    .common = { .part = { .name = "i2c_bus", .actions = actions },
                .type = "i2c",
                .start = start,
                .stop = stop },
    .exchange = exchange,
    .own_chips = own_chips,
};
