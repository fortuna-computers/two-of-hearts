/* The registers of the ES8311. Their values are those that Espressif's esp_codec_dev 1.6.2 writes
 * for our format, in its order.
 * Full description: doc/internals/nano.md "Sound" */
#include "es8311.h"

#include <stddef.h>
#include <stdint.h>

#include "log.h"
#include "nano.h"

#define ADDRESS 0x18
#define ID_HIGH 0xFD
#define ID_LOW 0xFE
#define VOLUME 0x32
#define VOLUME_BASE 91 /* half a dB a step: 100 gives 0xBF, which is 0 dB */

typedef struct {
    uint8_t number, value;
} Register;

static const Register setup[] = {
    /* Power, clocks and the chip as the slave. The first write to 0x44 may be lost. */
    { 0x0D, 0xFA }, { 0x44, 0x08 }, { 0x44, 0x08 }, { 0x01, 0x30 }, { 0x02, 0x00 },
    { 0x03, 0x10 }, { 0x16, 0x24 }, { 0x04, 0x10 }, { 0x05, 0x00 }, { 0x0B, 0x00 },
    { 0x0C, 0x00 }, { 0x10, 0x1F }, { 0x11, 0x7F }, { 0x00, 0x80 }, { 0x01, 0x3F },
    { 0x13, 0x10 }, { 0x1B, 0x0A }, { 0x1C, 0x6A }, { 0x44, 0x58 },
    /* The format. */
    { 0x09, 0x0C }, { 0x0A, 0x0C }, { 0x07, 0x00 }, { 0x08, 0xFF }, { 0x06, 0x03 },
    { 0x00, 0x80 }, { 0x01, 0x3F },
    /* Both converters on. The OS doesn't use the microphone, but the test does. */
    { 0x17, 0xBF }, { 0x0E, 0x02 }, { 0x12, 0x00 }, { 0x14, 0x1A }, { 0x0D, 0x01 },
    { 0x15, 0x40 }, { 0x37, 0x08 }, { 0x45, 0x00 }, { 0x31, 0x00 },
};

/* The chip is soldered to the board: if nobody answers, something is stuck. */
static Error exchange(const void *out, size_t out_size, void *in, size_t in_size)
{
    Error e = i2c_bus_exchange(ADDRESS, out, out_size, in, in_size);

    return e == ERROR_I2C_NOBODY ? ERROR_NO_ANSWER : e;
}

static Error write_register(Register r)
{
    return exchange((uint8_t[]){ r.number, r.value }, 2, NULL, 0);
}

static Error read_register(uint8_t number, uint8_t *value)
{
    return exchange(&number, 1, value, 1);
}

static Error check_chip(void)
{
    uint8_t high = 0, low = 0;
    Error e = read_register(ID_HIGH, &high);

    if (e == OK)
        e = read_register(ID_LOW, &low);
    if (e != OK) {
        log_error("sound", "the codec at 0x%02x: %s", ADDRESS, error_text(e));
        return e;
    }
    if (high == 0x83 && low == 0x11)
        return OK;
    log_error("sound", "the chip at 0x%02x is 0x%02x%02x, not an ES8311 (0x8311)", ADDRESS, high,
              low);
    return ERROR_NO_ANSWER;
}

Error es8311_start(void)
{
    Error e = check_chip();

    for (size_t i = 0; e == OK && i < sizeof setup / sizeof setup[0]; i++) {
        e = write_register(setup[i]);
        if (e != OK)
            log_error("sound", "register 0x%02x of the codec: %s", setup[i].number, error_text(e));
    }
    return e;
}

Error es8311_set_volume(unsigned volume)
{
    uint8_t value = volume == 0 ? 0 : (uint8_t)(VOLUME_BASE + volume);

    return write_register((Register){ VOLUME, value });
}
