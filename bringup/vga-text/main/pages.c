#include "pages.h"

#include <stdio.h>
#include <string.h>

#define LIGHT_GRAY 7
#define BLACK 0
#define FULL_BLOCK 0x2588

static void put_string(text_t *text, int column, int row, const char *string)
{
    for (; *string && column < text->columns; column++)
        text_put(text, column, row, *string++, LIGHT_GRAY, BLACK);
}

/* ---- The texts ---- */

void draw_full_page(text_t *text, const char *title)
{
    static const char words[] = "The quick brown fox jumps over the lazy dog. 0123456789 "
                                "{[(<>)]} #$%&*+-/=@\\^_|~ ";
    int next = 0;
    for (int row = 1; row < text->rows; row++) {
        for (int column = 0; column < text->columns; column++) {
            text_put(text, column, row, words[next], LIGHT_GRAY, BLACK);
            next = (next + 1) % (sizeof(words) - 1);
        }
    }
    put_string(text, 0, 0, title);
    text->cursor_column = strlen(title) + 1;
    text->cursor_row = 0;
    text->cursor_visible = true;
}

void draw_colors(text_t *text, const char *title)
{
    const int cell_columns = 6, left = 4, top = 4;
    put_string(text, 0, 0, title);
    put_string(text, 0, 1, "Ink across, paper down");
    for (int i = 0; i < TEXT_COLORS; i++) {
        char number[4];
        snprintf(number, sizeof(number), "%d", i);
        put_string(text, left + i * cell_columns + 2, top - 1, number);
        put_string(text, 0, top + i, number);
        for (int column = 0; column < TEXT_COLORS * cell_columns; column++)
            text_put(text, left + column, top + i, " Abg# "[column % cell_columns],
                     column / cell_columns, i);
    }
}

// Letters and full blocks in turns: a block shows where the border begins, a letter that nothing
// of it is cut.
void draw_edge(text_t *text, const char *title)
{
    const int last_column = text->columns - 1, last_row = text->rows - 1;
    for (int row = 0; row <= last_row; row++) {
        for (int column = 0; column <= last_column; column++) {
            if (row == 0 || row == last_row || column == 0 || column == last_column)
                text_put(text, column, row, (row + column) % 2 ? 'M' : FULL_BLOCK, LIGHT_GRAY,
                         BLACK);
        }
    }
    put_string(text, 3, 2, title);
    text->cursor_column = last_column;
    text->cursor_row = last_row;
    text->cursor_visible = true;
}

/* ---- The picture ---- */

#define RAMPS 4
#define LEVELS 16
#define WHITE_INDEX (RAMPS * LEVELS - 1)

void draw_ramps(uint8_t *framebuffer, int width, int height)
{
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            bool edge = x == 0 || y == 0 || x == width - 1 || y == height - 1;
            int step = y * RAMPS / height * LEVELS + x * LEVELS / width;
            framebuffer[y * width + x] = edge ? WHITE_INDEX : step;
        }
    }
}

void make_ramp_palette(uint16_t colors[PALETTE_SIZE])
{
    memset(colors, 0, PALETTE_SIZE * sizeof(colors[0]));
    for (int level = 0; level < LEVELS; level++) {
        colors[level] = level << 8;
        colors[LEVELS + level] = level << 4;
        colors[2 * LEVELS + level] = level;
        colors[3 * LEVELS + level] = level << 8 | level << 4 | level;
    }
}
