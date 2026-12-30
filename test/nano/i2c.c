/* The I2C bus, through i2c.h, with the codec of the board: the only chip that is always there. Only
 * reads it: what is written is the number of the register to read. */
#include "devices/i2c.h"

#include "driver/gpio.h"
#include "esp_memory_utils.h"
#include "nano.h"
#include "test.h"

#define CODEC 0x18
#define CODEC_ID 0xFD /* two registers */
#define NOBODY 0x2A
#define SDA_PIN GPIO_NUM_7

static Device *current;

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
}

static I2cEvents events = { .common = { "i2c", added_event, removed_event } };

static bool codec_answers(void)
{
    static const uint8_t registers[] = { CODEC_ID, CODEC_ID + 1 }, expected[] = { 0x83, 0x11 };

    for (int i = 0; i < 2; i++) {
        uint8_t value = 0;
        if (i2c_exchange(current, CODEC, &registers[i], 1, &value, 1) != OK ||
            value != expected[i])
            return false;
    }
    return true;
}

static void test_codec(void)
{
    int wrong = 0;

    CHECK(strcmp(current->name, "I2C bus") == 0);
    for (int i = 0; i < 1000; i++)
        wrong += !codec_answers();
    CHECK(wrong == 0);
}

/* The number of the register goes from there, and its value comes there. */
static void check_buffer(uint8_t *buffer)
{
    buffer[0] = CODEC_ID;
    buffer[1] = 0;
    CHECK(i2c_exchange(current, CODEC, buffer, 1, buffer + 1, 1) == OK);
    CHECK(buffer[1] == 0x83);
}

static void test_memory(void)
{
    uint8_t *internal = heap_caps_malloc(2, MALLOC_CAP_INTERNAL);
    uint8_t *psram = mem_alloc(2);

    CHECK(internal && esp_ptr_internal(internal));
    CHECK(psram && esp_ptr_external_ram(psram));
    check_buffer(internal);
    check_buffer(psram);
    heap_caps_free(internal);
    mem_free(psram);
}

static void test_nobody(void)
{
    uint8_t byte = 0;
    PartCounts before, after;

    part_counts(&i2c_bus_driver.common.part, &before);
    CHECK(i2c_exchange(current, CODEC, NULL, 0, NULL, 0) == OK);
    CHECK(i2c_exchange(current, NOBODY, NULL, 0, NULL, 0) == ERROR_I2C_NOBODY);
    CHECK(i2c_exchange(current, NOBODY, &byte, 1, NULL, 0) == ERROR_I2C_NOBODY);
    CHECK(i2c_exchange(current, NOBODY, NULL, 0, &byte, 1) == ERROR_I2C_NOBODY);
    CHECK(i2c_exchange(current, NOBODY, &byte, 1, &byte, 1) == ERROR_I2C_NOBODY);
    CHECK(codec_answers());

    Recovery r = recovery_begin(&i2c_bus_driver.common);
    CHECK(!driver_retry(&r, ERROR_I2C_NOBODY));
    part_counts(&i2c_bus_driver.common.part, &after);
    CHECK(after.errors == before.errors && after.restarts == before.restarts);
}

static void test_sizes(void)
{
    uint8_t *buffer = mem_alloc(I2C_SIZE_MAX + 1);
    uint8_t number = CODEC_ID;

    CHECK(buffer != NULL);
    CHECK(i2c_exchange(current, 0x80, NULL, 0, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(i2c_exchange(current, CODEC, &number, 1, buffer, I2C_SIZE_MAX + 1) ==
          ERROR_BAD_REQUEST);
    CHECK(i2c_exchange(current, CODEC, buffer, I2C_SIZE_MAX + 1, NULL, 0) == ERROR_BAD_REQUEST);

    uint64_t start_us = time_now_us();
    CHECK(i2c_exchange(current, CODEC, &number, 1, buffer, I2C_SIZE_MAX) == OK);
    CHECK(time_now_us() - start_us < 600000);
    mem_free(buffer);
}

/* ---- Two threads ---- */

static atomic_int readers, wrong_readings;

static void read_often(void *arg)
{
    (void)arg;
    for (int i = 0; i < 500; i++)
        if (!codec_answers())
            atomic_fetch_add(&wrong_readings, 1);
    atomic_fetch_sub(&readers, 1);
}

static void test_threads(void)
{
    atomic_store(&readers, 2);
    CHECK(thread_create("reader1", read_often, NULL, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("reader2", read_often, NULL, 8192, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&readers) == 0);
    CHECK(atomic_load(&readers) == 0 && atomic_load(&wrong_readings) == 0);
}

/* ---- */

static void test_scan(void)
{
    char answer[256];
    Part *part = &i2c_bus_driver.common.part;
    const Action *scan = part_action_find(part, "scan");

    CHECK(scan != NULL);
    CHECK(part_action_run(part, scan, NULL, 0, answer, sizeof answer) == OK);
    CHECK(strstr(answer, "0x18") != NULL);
    CHECK(part_action_run(part, scan, NULL, 0, answer, 3) == OK); /* the log has it */
}

/* The test takes a pin from the bus, as a chip that holds the line would. */
static void test_stuck(void)
{
    CHECK(gpio_reset_pin(SDA_PIN) == ESP_OK);
    CHECK(gpio_set_level(SDA_PIN, 0) == ESP_OK);
    CHECK(gpio_set_direction(SDA_PIN, GPIO_MODE_OUTPUT) == ESP_OK);

    uint8_t number = CODEC_ID, value;
    uint64_t start_us = time_now_us();
    CHECK(i2c_exchange(current, CODEC, &number, 1, &value, 1) == ERROR_NO_ANSWER);
    CHECK(time_now_us() - start_us < 1000000);

    CHECK(driver_restart(&i2c_bus_driver.common) == OK);
    CHECK(current && codec_answers());
}

/* The codec may not answer without the clock that sound gives it. Without the others, whose stop
 * may wait for the C6. */
static Driver *const list[] = { &i2c_bus_driver.common, &sound_driver.common, NULL };

void kernel_main(void)
{
    events_register(&events.common);
    drivers_start(list);
    CHECK(current != NULL);
    if (!current)
        test_end();
    test_codec();
    test_memory();
    test_nobody();
    test_sizes();
    test_threads();
    test_scan();
    test_stuck();
    drivers_stop();
    CHECK(!current);
    CHECK(i2c_bus_exchange(CODEC, NULL, 0, NULL, 0) == ERROR_GONE);
    test_end();
}
