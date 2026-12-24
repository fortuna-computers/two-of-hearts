#include "bus.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

#define SDA_GPIO GPIO_NUM_7
#define SCL_GPIO GPIO_NUM_8
#define SETTLE_US 100
#define CLOCKS_PER_BYTE 9 // with the acknowledge

#define FIRST_ADDRESS 0x08
#define LAST_ADDRESS 0x77
#define SAFE_HZ 100000

#define CODEC_ID_OFFSET 0xFD
static const uint8_t codec_id[] = {0x83, 0x11};

#define PROBE_TIMEOUT_MS 50
#define READ_TIMEOUT_MS 200 // the longest reading, 128 bytes at 20 kHz, takes about 60
#define CLOCK_WAIT_US 20000 // for a device that holds SCL low
// The driver gives one error for "nobody acknowledged" and for "timeout". Acknowledges are only
// missed in the first bytes, about 1.5 ms at 20 kHz, and a timeout comes much later.
#define NO_ANSWER_MAX_US 10000

typedef struct {
    gpio_num_t gpio;
    const char *name;
} line_t;

static const line_t sda = {SDA_GPIO, "SDA"};
static const line_t scl = {SCL_GPIO, "SCL"};

static const uint8_t addresses[BUS_DEVICES] = {[BUS_CODEC] = 0x18, [BUS_MONITOR] = 0x50};

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t devices[BUS_DEVICES];

static bool succeeded(esp_err_t err, const char *what)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

static bool is_high(line_t line)
{
    return gpio_get_level(line.gpio);
}

static void drive(line_t line, int level)
{
    ESP_ERROR_CHECK(gpio_set_level(line.gpio, level));
    esp_rom_delay_us(SETTLE_US);
}

static bool line_failed(line_t line, const char *what)
{
    printf("FAILED: %s (GPIO %d) %s\n", line.name, line.gpio, what);
    return false;
}

static bool check_pull_up(line_t line)
{
    ESP_ERROR_CHECK(gpio_reset_pin(line.gpio));
    ESP_ERROR_CHECK(gpio_set_direction(line.gpio, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(line.gpio, GPIO_PULLDOWN_ONLY));
    esp_rom_delay_us(SETTLE_US);
    bool high = is_high(line);
    ESP_ERROR_CHECK(gpio_set_pull_mode(line.gpio, GPIO_FLOATING));
    if (!high)
        return line_failed(line, "stays low: shorted to GND, the level shifter without 3.3 V, or "
                                 "a loose wire. If the monitor's cable is in, try with it out. A "
                                 "device interrupted in the middle of a reading does this too: "
                                 "try with the power off and on");
    return true;
}

static bool check_drive(line_t line, line_t other)
{
    ESP_ERROR_CHECK(gpio_set_level(line.gpio, 1));
    ESP_ERROR_CHECK(gpio_set_direction(line.gpio, GPIO_MODE_INPUT_OUTPUT_OD));
    drive(line, 0);
    bool went_low = !is_high(line);
    bool other_high = is_high(other);
    drive(line, 1);
    bool went_high = is_high(line);
    ESP_ERROR_CHECK(gpio_set_direction(line.gpio, GPIO_MODE_INPUT));

    if (!went_low)
        return line_failed(line, "can't be pulled low: shorted to 3.3 V");
    if (!other_high) {
        printf("FAILED: %s (GPIO %d) and %s (GPIO %d) are shorted to each other\n", line.name,
               line.gpio, other.name, other.gpio);
        return false;
    }
    if (!went_high)
        return line_failed(line, "stays low after we release it");
    return true;
}

// A reset in the middle of a reading leaves the device waiting for the rest of its clocks, with SDA
// low if it was sending a 0, and it survives any number of resets of ours. Nine clocks with SDA
// released finish its byte without an acknowledge, and the stop ends the reading.
static void release_bus(void)
{
    const line_t both[] = {sda, scl};
    for (int i = 0; i < 2; i++) {
        ESP_ERROR_CHECK(gpio_reset_pin(both[i].gpio));
        ESP_ERROR_CHECK(gpio_set_pull_mode(both[i].gpio, GPIO_FLOATING));
        ESP_ERROR_CHECK(gpio_set_level(both[i].gpio, 1));
        ESP_ERROR_CHECK(gpio_set_direction(both[i].gpio, GPIO_MODE_INPUT_OUTPUT_OD));
    }
    esp_rom_delay_us(SETTLE_US);
    bool was_held = !is_high(sda);
    for (int i = 0; i < CLOCKS_PER_BYTE; i++) {
        drive(scl, 0);
        drive(scl, 1);
    }
    drive(scl, 0);
    drive(sda, 0);
    drive(scl, 1);
    drive(sda, 1);
    if (was_held)
        printf("SDA was held low at the start: %s after 9 clocks and a stop\n",
               is_high(sda) ? "free" : "still low");
}

bool bus_check_lines(void)
{
    release_bus();
    bool sda_ok = check_pull_up(sda);
    bool scl_ok = check_pull_up(scl);
    if (!(sda_ok && scl_ok && check_drive(sda, scl) && check_drive(scl, sda)))
        return false;
    printf("lines: SDA and SCL are pulled up and not shorted\n");
    return true;
}

void bus_print_levels(void)
{
    printf("lines: SDA %s, SCL %s\n", is_high(sda) ? "high" : "low", is_high(scl) ? "high" : "low");
}

static bool add_device(bus_device_t device, uint32_t hz)
{
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addresses[device],
        .scl_speed_hz = hz,
        .scl_wait_us = CLOCK_WAIT_US,
    };
    return succeeded(i2c_master_bus_add_device(bus, &config, &devices[device]), "I2C device");
}

bool bus_start(void)
{
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = SDA_GPIO,
        .scl_io_num = SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false, // the level shifter's own are under test
    };
    return succeeded(i2c_new_master_bus(&config, &bus), "I2C bus") &&
           add_device(BUS_CODEC, SAFE_HZ) && add_device(BUS_MONITOR, SAFE_HZ);
}

bool bus_set_monitor_speed(uint32_t hz)
{
    return succeeded(i2c_master_bus_rm_device(devices[BUS_MONITOR]), "removing the monitor") &&
           add_device(BUS_MONITOR, hz);
}

bus_result_t bus_read(bus_device_t device, uint8_t offset, uint8_t *data, size_t size)
{
    int64_t start = esp_timer_get_time();
    esp_err_t err =
        i2c_master_transmit_receive(devices[device], &offset, 1, data, size, READ_TIMEOUT_MS);
    if (err == ESP_OK)
        return BUS_OK;
    bool slow = esp_timer_get_time() - start > NO_ANSWER_MAX_US;
    return slow || !is_high(sda) || !is_high(scl) ? BUS_TIMEOUT : BUS_NO_ANSWER;
}

static bus_result_t read_codec_id(uint8_t id[sizeof(codec_id)])
{
    for (int i = 0; i < sizeof(codec_id); i++) {
        bus_result_t result = bus_read(BUS_CODEC, CODEC_ID_OFFSET + i, &id[i], 1);
        if (result != BUS_OK)
            return result;
    }
    return id[0] == codec_id[0] && id[1] == codec_id[1] ? BUS_OK : BUS_WRONG;
}

bus_result_t bus_check_codec(void)
{
    uint8_t id[sizeof(codec_id)];
    return read_codec_id(id);
}

const char *bus_result_name(bus_result_t result)
{
    static const char *const names[] = {
        [BUS_OK] = "yes",
        [BUS_NO_ANSWER] = "no",
        [BUS_TIMEOUT] = "timeout",
        [BUS_WRONG] = "wrong data",
    };
    return names[result];
}

static void recover(void)
{
    bus_print_levels();
    esp_err_t err = i2c_master_bus_reset(bus);
    printf("bus reset: %s; after it, ", esp_err_to_name(err));
    bus_print_levels();
    printf("codec after the reset: %s\n", bus_result_name(bus_check_codec()));
}

static bool find_codec(void)
{
    uint8_t id[sizeof(codec_id)];
    bus_result_t result = read_codec_id(id);
    switch (result) {
    case BUS_OK:
        printf("codec: ES8311, ID 0x%02x%02x\n", id[0], id[1]);
        return true;
    case BUS_WRONG:
        printf("FAILED: the codec acknowledges, but its ID is 0x%02x%02x instead of 0x%02x%02x\n",
               id[0], id[1], codec_id[0], codec_id[1]);
        return false;
    default:
        printf("FAILED: the codec doesn't answer (%s): the board's own bus doesn't work\n",
               result == BUS_TIMEOUT ? "timeout" : "no acknowledge");
        if (result == BUS_TIMEOUT)
            recover();
        return false;
    }
}

bool bus_find_devices(void)
{
    if (!find_codec())
        return false;

    bool monitor_found = false;
    for (int address = FIRST_ADDRESS; address <= LAST_ADDRESS; address++) {
        esp_err_t err = i2c_master_probe(bus, address, PROBE_TIMEOUT_MS);
        if (err == ESP_ERR_NOT_FOUND)
            continue;
        if (err != ESP_OK) {
            printf("FAILED: looking for address 0x%02x: %s\n", address, esp_err_to_name(err));
            recover();
            return false;
        }
        printf("address 0x%02x answers%s\n", address,
               address == addresses[BUS_CODEC]     ? " (codec)"
               : address == addresses[BUS_MONITOR] ? " (monitor)"
                                                   : "");
        monitor_found = monitor_found || address == addresses[BUS_MONITOR];
    }
    if (!monitor_found)
        printf("FAILED: the codec answers, the monitor doesn't: check VGA pins 9, 12, 15, the "
               "shifter's HV side and the cable\n");
    return monitor_found;
}
