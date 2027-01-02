/* Graphics: a full-screen picture with a palette, and a text mode.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_GRAPHICS_H
#define DEVICES_GRAPHICS_H

#include "driver.h"
#include "program-types.h" /* TextCell */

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
    Error (*current_mode)(Device *, GraphicsMode *mode, unsigned *pictures, Framebuffer *out);
    Error (*show_picture)(Device *, unsigned picture);
    Error (*copy)(Device *, const uint8_t *from, uint32_t from_bytes_per_line,
                  unsigned picture, const Rectangle *to, int transparent);
    Error (*open_text)(Device *, unsigned *columns, unsigned *rows);
    Error (*write_text)(Device *, unsigned column, unsigned row, const TextCell *cells,
                        unsigned count);
    Error (*scroll_text)(Device *, unsigned rows);
    Error (*place_cursor)(Device *, unsigned column, unsigned row, bool visible);
    Error (*close_text)(Device *, bool *picture_kept);

    /* Optional. */
    Error (*palette)(Device *, void **memory, size_t *size);
    Error (*set_palette)(Device *, unsigned first, unsigned count, const Color *colors);
    Error (*set_game_rectangle)(Device *, const GameRectangle *game, const Color *palette);
    Error (*fill)(Device *, unsigned picture, const Rectangle *, uint8_t color);

    /* Optional. The text mode after a kernel crash, with no locks, interrupts or memory
     * allocation. crash_open_text starts the video again from zero, in the mode it had, or in the
     * driver's first one if none was set. ERROR_GONE: no mode was set, and this driver can't start
     * without one. */
    Error (*crash_open_text)(unsigned *columns, unsigned *rows);
    Error (*crash_write_text)(unsigned column, unsigned row, const TextCell *cells,
                              unsigned count);
    Error (*crash_scroll_text)(unsigned rows);
    Error (*crash_place_cursor)(unsigned column, unsigned row, bool visible);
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
 * `out` gets the framebuffer, or zeros in a mode without one. Each picture has one address, the same
 * in every mode and valid for ever, also after the device went away: what is still drawn there at the
 * old size appears on the new picture. The pictures of the new mode are black, and picture 0 shows; the
 * palette keeps its colors. 2 pictures in a mode without two_pictures: ERROR_BAD_REQUEST.
 * ERROR_NO_MEMORY only when a picture is asked for the first time.
 * GAME_WIDTH x GAME_HEIGHT, the game mode, is shown at 2x, in a signal that the driver chooses by the one
 * that is on, with black around it where the signal is bigger. The text mode has the signal's size.
 * Ends the game rectangle, and a running copy or fill first. On an error, the old mode stays. */
static inline Error graphics_set_mode(Device *d, uint16_t width, uint16_t height, uint16_t colors,
                                      unsigned pictures, Framebuffer *out)
{
    return DEVICE_CALL(GraphicsDriver, d, set_mode, (d, width, height, colors, pictures, out));
}

/* The mode that was set, with how many pictures, and the framebuffer as graphics_set_mode gave it.
 * mode->monitor is MONITOR_UNKNOWN, as the monitor isn't asked. ERROR_GONE: no mode was set. */
static inline Error graphics_current_mode(Device *d, GraphicsMode *mode, unsigned *pictures,
                                          Framebuffer *out)
{
    return DEVICE_CALL(GraphicsDriver, d, current_mode, (d, mode, pictures, out));
}

/* With 2 pictures: shows picture 0 or 1 from the next frame on. */
static inline Error graphics_show_picture(Device *d, unsigned picture)
{
    return DEVICE_CALL(GraphicsDriver, d, show_picture, (d, picture));
}

/* Optional: ERROR_NOT_SUPPORTED where the palette is fixed, or not in reach. Gives the palette itself,
 * in the format of the hardware, from which each frame is made: what is written there shows from the
 * next frame on, as with graphics_set_palette, which writes in the same memory. Also before the first
 * mode. The address never changes and is valid for ever. In both of today's drivers: 256 uint16_t,
 * 0x0RGB. */
static inline Error graphics_palette(Device *d, void **memory, size_t *size)
{
    return DEVICE_CALL(GraphicsDriver, d, palette, (d, memory, size));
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
 * game's colors, 256, or NULL to keep the ones it had, black before the first. A NULL game ends it, and so
 * do graphics_set_mode and a restart of the driver. The text mode hides it.
 * ERROR_BAD_REQUEST, with nothing changed: no mode was set, the mode has no game_rectangle, `pixels` is
 * NULL, or `bytes_per_line` is under GAME_WIDTH. */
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

/* ---- The text mode: a grid of characters shown instead of the picture, which stays as it was.
 * The picture's calls go on working on it, unseen, and the frame events go on. set_mode ends
 * it. ---- */

/* Shows an empty grid (spaces, ink 7, paper 0), with the cursor hidden, from the next frame on at
 * the latest, also if the text mode was already open. ERROR_GONE: no mode was set. */
static inline Error graphics_open_text(Device *d, unsigned *columns, unsigned *rows)
{
    return DEVICE_CALL(GraphicsDriver, d, open_text, (d, columns, rows));
}

/* Writes `count` characters within one row. ERROR_BAD_REQUEST, with nothing written, if they
 * don't fit there, a color is above 15 or the text mode isn't open. */
static inline Error graphics_write_text(Device *d, unsigned column, unsigned row,
                                        const TextCell *cells, unsigned count)
{
    return DEVICE_CALL(GraphicsDriver, d, write_text, (d, column, row, cells, count));
}

/* Moves the text up by `rows`; empty rows come in below. More than there are empties all. The
 * cursor stays where it is. ERROR_BAD_REQUEST without the text mode. */
static inline Error graphics_scroll_text(Device *d, unsigned rows)
{
    return DEVICE_CALL(GraphicsDriver, d, scroll_text, (d, rows));
}

/* The cursor is a blinking block; placing it starts the blinking again, with the block showing.
 * ERROR_BAD_REQUEST outside the grid, also when hidden, or without the text mode. */
static inline Error graphics_place_cursor(Device *d, unsigned column, unsigned row, bool visible)
{
    return DEVICE_CALL(GraphicsDriver, d, place_cursor, (d, column, row, visible));
}

/* The picture comes back, with its mode, framebuffer address and palette. `picture_kept` false:
 * its pixels were lost, and all must be drawn again. OK too if the text mode wasn't open;
 * ERROR_GONE if no mode was set. */
static inline Error graphics_close_text(Device *d, bool *picture_kept)
{
    return DEVICE_CALL(GraphicsDriver, d, close_text, (d, picture_kept));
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
