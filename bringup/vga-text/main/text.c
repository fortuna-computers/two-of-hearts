#include "text.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"

#define CHARACTERS_END 0x10000 // the font has none above
#define MAX_SHAPES 1024
#define NO_INK 7
#define CACHE_LINE 64

_Static_assert(sizeof(cell_t) == sizeof(uint32_t), "a cell is written whole");

// In internal RAM, as the interrupt reads it: DRAM_ATTR because constants go to PSRAM.
DRAM_ATTR const uint16_t text_colors[TEXT_COLORS] = {
    0x000, 0xA00, 0x0A0, 0xA50, 0x00A, 0xA0A, 0x0AA, 0xAAA,
    0x555, 0xF55, 0x5F5, 0xFF5, 0x55F, 0xF5F, 0x5FF, 0xFFF,
};

static uint16_t characters[MAX_SHAPES]; // by shape
static int shape_count;

bool text_init(void)
{
    const uint8_t *unknown = font_shape('?');
    for (uint32_t c = ' '; c < CHARACTERS_END; c++) {
        if (font_shape(c) == unknown && c != '?')
            continue;
        if (shape_count == MAX_SHAPES) {
            printf("FAILED: the font has more than %d characters\n", MAX_SHAPES);
            return false;
        }
        characters[shape_count++] = c;
    }
    return true;
}

static int columns_of(int width)
{
    return width / FONT_WIDTH - 2;
}

static int rows_of(int height)
{
    return height / FONT_HEIGHT - 2;
}

bool text_allocate(text_memory_t *memory, int width, int height, uint32_t capabilities)
{
    size_t cells_size = columns_of(width) * rows_of(height) * sizeof(cell_t);
    size_t shapes_size = shape_count * sizeof(shape_t);
    memory->cells = heap_caps_aligned_alloc(CACHE_LINE, cells_size, capabilities);
    memory->shapes = heap_caps_aligned_alloc(CACHE_LINE, shapes_size, capabilities);
    if (!memory->cells || !memory->shapes) {
        printf("FAILED: no memory for the text\n");
        return false;
    }
    for (int i = 0; i < shape_count; i++)
        memcpy(memory->shapes[i], font_shape(characters[i]), sizeof(shape_t));
    printf("text: cells %u bytes at %p, %d shapes %u bytes at %p\n", (unsigned)cells_size,
           memory->cells, shape_count, (unsigned)shapes_size, memory->shapes);
    return true;
}

void text_open(text_t *text, const text_memory_t *memory, int width, int height)
{
    int columns = columns_of(width), rows = rows_of(height);
    *text = (text_t){
        .width = width,
        .height = height,
        .columns = columns,
        .rows = rows,
        // Even, so that the pixels of two cells are whole words; a pixel off the center at most.
        .left = ((width - columns * FONT_WIDTH) / 2 + 1) & ~1,
        .top = (height - rows * FONT_HEIGHT) / 2,
        .cells = memory->cells,
        .shapes = memory->shapes,
    };
    for (int row = 0; row < rows; row++) {
        for (int column = 0; column < columns; column++)
            text_put(text, column, row, ' ', NO_INK, 0);
    }
}

static int shape_of(uint32_t character)
{
    int unknown = 0;
    for (int i = 0; i < shape_count; i++) {
        if (characters[i] == character)
            return i;
        if (characters[i] == '?')
            unknown = i;
    }
    return unknown;
}

void text_put(text_t *text, int column, int row, uint32_t character, int ink, int paper)
{
    union {
        cell_t cell;
        uint32_t whole;
    } value = {.cell = {shape_of(character), ink, paper}};
    volatile uint32_t *cell = (volatile uint32_t *)&text->cells[row * text->columns + column];
    *cell = value.whole;
}

int text_shape_count(void)
{
    return shape_count;
}

uint32_t text_character(int shape)
{
    return characters[shape];
}

// Which of two pixels are ink, for two bits of a shape. The first pixel is the low half of a word.
DRAM_ATTR static const uint32_t pair_masks[4] = {0, 0xFFFF0000, 0x0000FFFF, 0xFFFFFFFF};

// What a cell needs for one line. No branch depends on its bits: they are as good as random, and
// each wrong guess of the processor costs more than the pixel.
typedef struct {
    uint32_t bits;            // of the shape's row, the leftmost pixel in bit 7
    uint32_t paper, contrast; // twice the color, in a word; ink = paper ^ contrast
} strip_t;

static inline __attribute__((always_inline)) strip_t strip_of(uint8_t bits, int ink, int paper)
{
    uint32_t two_papers = text_colors[paper] * 0x10001u;
    return (strip_t){bits, two_papers, two_papers ^ text_colors[ink] * 0x10001u};
}

// Two pixels, the first one at `shift` + 1 of the bits.
static inline __attribute__((always_inline)) uint32_t two_pixels(strip_t s, int shift)
{
    return s.paper ^ (s.contrast & pair_masks[s.bits >> shift & 3]);
}

// 14 pixels, from a whole word on.
static inline __attribute__((always_inline)) void draw_two_cells(uint32_t *out, strip_t a,
                                                                 strip_t b)
{
    out[0] = two_pixels(a, 6);
    out[1] = two_pixels(a, 4);
    out[2] = two_pixels(a, 2);
    out[3] = (two_pixels(a, 0) & 0xFFFF) | (two_pixels(b, 7) & 0xFFFF0000);
    out[4] = two_pixels(b, 5);
    out[5] = two_pixels(b, 3);
    out[6] = two_pixels(b, 1);
}

static inline __attribute__((always_inline)) void draw_cell(uint16_t *out, strip_t s)
{
    for (int x = 0; x < FONT_WIDTH; x++)
        out[x] = s.paper ^ (s.contrast & -(s.bits >> (7 - x) & 1));
}

IRAM_ATTR void text_make_line(const text_t *text, int y, bool cursor_lit, uint16_t *out)
{
    int text_y = y - text->top;
    if (text_y < 0 || text_y >= text->rows * FONT_HEIGHT) {
        memset(out, 0, text->width * sizeof(*out));
        return;
    }
    const int row = text_y / FONT_HEIGHT, shape_row = text_y % FONT_HEIGHT;
    const cell_t *cells = &text->cells[row * text->columns];
    const shape_t *shapes = text->shapes;
    const int right = text->left + text->columns * FONT_WIDTH;

    memset(out, 0, text->left * sizeof(*out));
    uint16_t *to = out + text->left;
    int i = 0;
    for (; i + 1 < text->columns; i += 2, to += 2 * FONT_WIDTH) {
        const cell_t a = cells[i], b = cells[i + 1];
        draw_two_cells((uint32_t *)to, strip_of(shapes[a.shape][shape_row], a.ink, a.paper),
                       strip_of(shapes[b.shape][shape_row], b.ink, b.paper));
    }
    if (i < text->columns) {
        const cell_t last = cells[i];
        draw_cell(to, strip_of(shapes[last.shape][shape_row], last.ink, last.paper));
        to += FONT_WIDTH;
    }
    memset(to, 0, (text->width - right) * sizeof(*out));

    if (cursor_lit && text->cursor_visible && row == text->cursor_row) {
        uint8_t bits = shapes[cells[text->cursor_column].shape][shape_row];
        draw_cell(out + text->left + text->cursor_column * FONT_WIDTH,
                  strip_of(bits, TEXT_CURSOR_INK, TEXT_CURSOR_PAPER));
    }
}
