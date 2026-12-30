/* Graphics: a full-screen picture with a palette.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_GRAPHICS_H
#define DEVICES_GRAPHICS_H

#include "driver.h"

typedef enum { MONITOR_UNKNOWN, MONITOR_ACCEPTS, MONITOR_REFUSES } MonitorAnswer;

typedef struct {
    uint16_t width, height;
    uint16_t colors; /* size of the palette, at most 256 */
    MonitorAnswer monitor;
    /* What the hardware has in this mode. */
    bool framebuffer;     /* graphics_set_mode gives its address */
    bool two_pictures;
    bool changes_palette; /* false: its colors are fixed */
    bool game_rectangle;
} GraphicsMode;

/* One byte per pixel, a palette number: (x, y) is at pixels + y * bytes_per_line + x. All zero
 * in a mode without a framebuffer. */
typedef struct {
    uint8_t *pixels;
    uint8_t *second; /* NULL with one picture */
    uint32_t bytes_per_line;
} Framebuffer;

typedef struct {
    uint8_t red, green, blue;
} Color;

typedef struct {
    uint16_t x, y, width, height;
} Rectangle;

#define NO_TRANSPARENT (-1)

#define GAME_WIDTH 320
#define GAME_HEIGHT 240

typedef struct {
    const uint8_t *pixels;   /* GAME_WIDTH x GAME_HEIGHT */
    uint32_t bytes_per_line;
    int16_t x, y;            /* of its corner on the screen; part of it may be outside */
    uint8_t key;             /* shown only where the picture has this number */
} GameRectangle;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*modes)(Device *, GraphicsMode *list, unsigned size, unsigned *count);
    Error (*set_mode)(Device *, uint16_t width, uint16_t height, uint16_t colors,
                      unsigned pictures, Framebuffer *out);
    Error (*show_picture)(Device *, unsigned picture);
    Error (*copy)(Device *, const uint8_t *from, uint32_t from_bytes_per_line,
                  unsigned picture, const Rectangle *to, int transparent);

    /* Optional. */
    Error (*set_palette)(Device *, unsigned first, unsigned count, const Color *colors);
    Error (*set_game_rectangle)(Device *, const GameRectangle *game, const Color *palette);
    Error (*fill)(Device *, unsigned picture, const Rectangle *, uint8_t color);

    /* Optional. After a kernel crash: starts the video again from zero, without interrupts,
     * locks or memory allocation. mode->width 0: the mode it had, filled in on return. The first
     * `count` colors of the palette are set, the others are black. The framebuffer goes in
     * `memory`, or stays where it is if `memory` is NULL (ERROR_NO_MEMORY if it is too small for
     * the mode). ERROR_GONE: no mode was set. A driver without a framebuffer leaves it NULL or
     * answers ERROR_NOT_SUPPORTED. */
    Error (*crash_graphics_set_mode)(GraphicsMode *mode, const Color *palette, unsigned count,
                                     void *memory, size_t size, Framebuffer *out);
} GraphicsDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*frame_event)(Device *);
    void (*drawn_event)(Device *);
} GraphicsEvents;

/* ---- Calls: from the module to the driver ---- */

/* Lists the modes the hardware can produce, and for each whether the monitor accepts it and what
 * the hardware has in it.
 * Fills at most `size` entries; `count` gets how many exist, even if they didn't all fit. */
static inline Error graphics_modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count)
{
    return DEVICE_CALL(GraphicsDriver, d, modes, (d, list, size, count));
}

/* Changes the mode, with 1 picture or 2 (to draw on one while the other is shown).
 * `out` gets the framebuffer's new address, or zeros in a mode without one: the old address is no
 * longer valid. 2 pictures in a mode without two_pictures: ERROR_BAD_REQUEST.
 * Ends a running copy or fill first. On an error, the old mode stays. */
static inline Error graphics_set_mode(Device *d, uint16_t width, uint16_t height, uint16_t colors,
                                      unsigned pictures, Framebuffer *out)
{
    return DEVICE_CALL(GraphicsDriver, d, set_mode, (d, width, height, colors, pictures, out));
}

/* With 2 pictures: shows picture 0 or 1 from the next frame on. */
static inline Error graphics_show_picture(Device *d, unsigned picture)
{
    return DEVICE_CALL(GraphicsDriver, d, show_picture, (d, picture));
}

/* Optional: ERROR_NOT_SUPPORTED where the palette is fixed. Changes `count` colors of the palette,
 * starting at `first`, at the next frame. The driver rounds them to what the hardware has.
 * ERROR_BAD_REQUEST beyond the mode's colors. */
static inline Error graphics_set_palette(Device *d, unsigned first, unsigned count,
                                         const Color *colors)
{
    return DEVICE_CALL(GraphicsDriver, d, set_palette, (d, first, count, colors));
}

/* Starts copying pixels from any memory to a rectangle of a picture, and returns at once. `from`
 * must stay untouched until graphics_drawn_event. The pixels of the palette number `transparent`
 * are skipped; NO_TRANSPARENT copies all. Pixels beside the rectangle are never disturbed, even if
 * the CPU is drawing there. ERROR_BAD_REQUEST if a copy or fill is running, if the rectangle goes
 * outside the picture, or if `transparent` is outside -1 to 255. */
static inline Error graphics_copy(Device *d, const uint8_t *from, uint32_t from_bytes_per_line,
                                  unsigned picture, const Rectangle *to, int transparent)
{
    return DEVICE_CALL(GraphicsDriver, d, copy,
                       (d, from, from_bytes_per_line, picture, to, transparent));
}

/* Optional. Shows the game's buffer at 2x over the picture, from the next frame on, with the
 * game's colors, 256, or NULL to keep the ones it had. A NULL game ends it. */
static inline Error graphics_set_game_rectangle(Device *d, const GameRectangle *game,
                                                const Color *palette)
{
    return DEVICE_CALL(GraphicsDriver, d, set_game_rectangle, (d, game, palette));
}

/* Optional. The same, but fills the rectangle with one color. */
static inline Error graphics_fill(Device *d, unsigned picture, const Rectangle *rectangle,
                                  uint8_t color)
{
    return DEVICE_CALL(GraphicsDriver, d, fill, (d, picture, rectangle, color));
}

/* ---- Events: from the driver to the module, possibly in an interrupt ---- */

/* A new frame is starting. It already uses every graphics_show_picture and graphics_set_palette
 * that returned before this, and the last graphics_set_game_rectangle, so the picture no longer
 * shown and the game's previous buffer can be drawn on. */
static inline void graphics_frame_event(Device *d)
{
    DEVICE_EVENT(GraphicsEvents, d, frame_event, (d));
}

/* The copy or fill has ended. Comes exactly once for each one accepted, unless the device
 * goes away. */
static inline void graphics_drawn_event(Device *d)
{
    DEVICE_EVENT(GraphicsEvents, d, drawn_event, (d));
}

#endif
