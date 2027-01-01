/* /dev/screen/palette, and the system colors, with which it starts. */
#include "screen/pixels.h"

#define CUBE_SIDE 6
#define CUBE (CUBE_SIDE * CUBE_SIDE * CUBE_SIDE)
#define COLORS 256

static DriverBlock palette; /* one for ever, as its memory */
static bool no_palette;
static bool colors_set;

/* A level of the hardware, 0 to 15, in 8 bits. */
static uint8_t in_8_bits(unsigned level)
{
    return (uint8_t)(level * 17);
}

/* 0 to 215: a cube, red * 36 + green * 6 + blue. 216 to 225: the grays that it lacks. The rest: black, for programs. */
static Color system_color(unsigned number)
{
    static const uint8_t cube[CUBE_SIDE] = { 0x0, 0x3, 0x6, 0x9, 0xc, 0xf };
    static const uint8_t grays[] = { 0x1, 0x2, 0x4, 0x5, 0x7, 0x8, 0xa, 0xb, 0xd, 0xe };

    if (number < CUBE)
        return (Color){ in_8_bits(cube[number / (CUBE_SIDE * CUBE_SIDE)]),
                        in_8_bits(cube[number / CUBE_SIDE % CUBE_SIDE]), in_8_bits(cube[number % CUBE_SIDE]) };
    uint8_t gray = number - CUBE < sizeof grays ? in_8_bits(grays[number - CUBE]) : 0;
    return (Color){ gray, gray, gray };
}

static Error set_system_colors(Device *d)
{
    Error e = OK;

    for (unsigned i = 0; i < COLORS && e == OK; i++) {
        Color color = system_color(i);

        e = graphics_set_palette(d, i, 1, &color);
    }
    return e;
}

Error palette_prepare(Device *d)
{
    void *memory;
    size_t size;
    Error e = graphics_palette(d, &memory, &size);

    no_palette = e != OK;
    if (e == OK)
        driver_block_set(&palette, memory, size);
    if (!colors_set && (e == OK || e == ERROR_NOT_SUPPORTED)) {
        e = set_system_colors(d);
        colors_set = e == OK;
    }
    return e == ERROR_NOT_SUPPORTED ? OK : e;
}

bool palette_exists(void)
{
    return !no_palette;
}

Error palette_open(Resource **resource)
{
    if (!palette.bytes)
        return ERROR_GONE;
    palette.used = true;
    *resource = &palette.resource;
    return OK;
}

uint64_t palette_size(void)
{
    return palette.size;
}

const void *palette_bytes(void)
{
    return palette.bytes;
}
