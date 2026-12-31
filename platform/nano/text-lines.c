/* The way of making a line in time was measured by bringup/vga-text (.claude/modules/kernel/video.md,
 * 14.15): what the interrupt reads is in the internal memory, and no branch depends on the letters. */
#include "text-lines.h"

#include <string.h>

#include "esp_attr.h"
#include "kernel.h"
#include "utilities/font.h"

#define DIRECT 128 /* the characters below it are their own place */
#define OTHERS 288 /* the font's characters above */
#define CHARACTERS_END 0x10000 /* of what a cell can hold */

#define CURSOR_PAPER 10 /* as in text-grid.c */
#define CURSOR_INK 0

/* Static variables are in the internal memory, unlike constants. */
static uint8_t shapes[DIRECT + OTHERS][FONT_HEIGHT];
static uint16_t others[OTHERS]; /* sorted; others[i] has the place DIRECT + i */
static uint16_t colors[16];     /* text_colors as 0x0RGB */

/* Which of two pixels are ink, for two bits of a shape. The first pixel is the low half of a word. */
static DRAM_ATTR const uint32_t pair_masks[4] = { 0, 0xffff0000, 0x0000ffff, 0xffffffff };

void text_lines_init(void)
{
    const uint8_t *unknown = font_shape('?');
    unsigned count = 0;

    for (unsigned c = 0; c < DIRECT; c++)
        memcpy(shapes[c], font_shape(c), FONT_HEIGHT);
    for (uint32_t c = DIRECT; c < CHARACTERS_END; c++) {
        const uint8_t *shape = font_shape(c);

        if (shape == unknown)
            continue;
        if (count == OTHERS)
            kernel_crash("the font has more characters than OTHERS of text-lines.c");
        memcpy(shapes[DIRECT + count], shape, FONT_HEIGHT);
        others[count++] = (uint16_t)c;
    }
    if (count != OTHERS) /* the search needs all of them */
        kernel_crash("the font has fewer characters than OTHERS of text-lines.c");

    for (unsigned i = 0; i < 16; i++) {
        const Color *c = &text_colors[i];
        colors[i] = (uint16_t)((c->red >> 4) << 8 | (c->green >> 4) << 4 | c->blue >> 4);
    }
}

TextCell text_lines_cell(TextCell cell)
{
    unsigned from = 0, to = OTHERS;

    if (cell.character < DIRECT)
        return cell;
    while (from < to) {
        unsigned middle = (from + to) / 2;

        if (others[middle] < cell.character)
            from = middle + 1;
        else
            to = middle;
    }
    bool found = from < OTHERS && others[from] == cell.character;
    cell.character = found ? (uint16_t)(DIRECT + from) : '?';
    return cell;
}

const uint8_t *text_lines_shape(TextCell cell)
{
    return shapes[cell.character];
}

/* What a cell needs for one line. */
typedef struct {
    uint32_t bits;            /* of the shape's row, with the leftmost pixel in bit 7 */
    uint32_t paper, contrast; /* twice the color, in a word; ink = paper ^ contrast */
} Strip;

static inline __attribute__((always_inline)) Strip strip_of(uint8_t bits, unsigned ink,
                                                            unsigned paper)
{
    uint32_t two_papers = colors[paper] * 0x10001u;

    return (Strip){ bits, two_papers, two_papers ^ colors[ink] * 0x10001u };
}

/* Two pixels, the first one at `shift` + 1 of the bits. */
static inline __attribute__((always_inline)) uint32_t two_pixels(Strip s, unsigned shift)
{
    return s.paper ^ (s.contrast & pair_masks[s.bits >> shift & 3]);
}

/* 14 pixels, from a whole word on. */
static inline __attribute__((always_inline)) void draw_two_cells(uint32_t *out, Strip a, Strip b)
{
    out[0] = two_pixels(a, 6);
    out[1] = two_pixels(a, 4);
    out[2] = two_pixels(a, 2);
    out[3] = (two_pixels(a, 0) & 0xffff) | (two_pixels(b, 7) & 0xffff0000);
    out[4] = two_pixels(b, 5);
    out[5] = two_pixels(b, 3);
    out[6] = two_pixels(b, 1);
}

static inline __attribute__((always_inline)) void draw_cell(uint16_t *out, Strip s)
{
    for (unsigned x = 0; x < FONT_WIDTH; x++)
        out[x] = (uint16_t)(s.paper ^ (s.contrast & -(s.bits >> (7 - x) & 1)));
}

IRAM_ATTR void text_lines_make(const TextGrid *grid, unsigned y, bool cursor_lit, uint16_t *out)
{
    const unsigned columns = grid->columns, height = grid->rows * FONT_HEIGHT;
    const unsigned left = ((grid->width - columns * FONT_WIDTH) / 2 + 1) & ~1u;
    const unsigned top = (grid->height - height) / 2;

    if (y < top || y >= top + height) {
        memset(out, 0, grid->width * sizeof *out);
        return;
    }

    const unsigned row = (y - top) / FONT_HEIGHT, line = (y - top) % FONT_HEIGHT;
    const TextCell *cells = &grid->cells[row * columns];
    uint16_t *to = out + left;
    unsigned i = 0;

    memset(out, 0, left * sizeof *out);
    for (; i + 1 < columns; i += 2, to += 2 * FONT_WIDTH) {
        const TextCell a = cells[i], b = cells[i + 1];
        draw_two_cells((uint32_t *)to, strip_of(shapes[a.character][line], a.ink, a.paper),
                       strip_of(shapes[b.character][line], b.ink, b.paper));
    }
    if (i < columns) {
        const TextCell last = cells[i];
        draw_cell(to, strip_of(shapes[last.character][line], last.ink, last.paper));
        to += FONT_WIDTH;
    }
    memset(to, 0, (size_t)(out + grid->width - to) * sizeof *out);

    if (cursor_lit && grid->cursor_visible && row == grid->cursor_row) {
        const uint8_t bits = shapes[cells[grid->cursor_column].character][line];
        draw_cell(out + left + grid->cursor_column * FONT_WIDTH,
                  strip_of(bits, CURSOR_INK, CURSOR_PAPER));
    }
}
