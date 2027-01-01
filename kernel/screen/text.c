#include "screen/text.h"

#include <string.h>

#include "resolver/mapping.h"

#define MOST_COLOR 15
#define CELL sizeof(TextCell)

static const TextCell empty_cell = { .character = ' ', .ink = 7, .paper = 0 };

/* One that was replaced stays until its last user closes it, since programs may have its cells mapped. */
typedef struct {
    Resource resource; /* first */
    bool used;
    bool replaced;
    bool send_all; /* the driver doesn't have what `shown` says */
    unsigned columns, rows;
    TextCell *cells; /* what programs map: they change it at any moment, without the lock */
    TextCell *shown; /* the last that was accepted, also with the text mode off. NULL once replaced */
    TextCell *next;  /* a copy of some cells, to be checked before anything changes. After `shown`, in its memory */
} Grid;

static Grid *grid; /* NULL: no screen came, or no memory */

static size_t count_of(const Grid *g)
{
    return (size_t)g->columns * g->rows;
}

/* ---- To the driver ---- */

/* Some cells of one row, from `next`. OK too if there is nowhere to show them. */
static Error send(Grid *g, size_t first, size_t count)
{
    Device *d = screen_showing_text();
    Error e = OK;

    if (d) {
        e = screen_driver_answer(graphics_write_text(d, (unsigned)(first % g->columns),
                                                     (unsigned)(first / g->columns), g->next + first,
                                                     (unsigned)count));
        if (e == OK)
            screen_state.cells_sent += (unsigned)count;
    }
    return e;
}

static bool differs(const Grid *g, size_t i)
{
    return g->send_all || memcmp(&g->shown[i], &g->next[i], CELL) != 0;
}

/* Accepts those of `next`, already checked, and shows them. Cells side by side go together. */
static Error send_changes(Grid *g, size_t first, size_t count)
{
    const size_t end = first + count;
    Error e = OK;

    for (size_t i = first; i < end; i++)
        if (g->next[i].character == 0) /* as new memory has; the font would show a "?" */
            g->next[i].character = ' ';
    for (size_t i = first; i < end && e == OK;) {
        size_t start = i, row_end = (i / g->columns + 1) * g->columns;

        while (i < end && i < row_end && differs(g, i))
            i++;
        if (i > start)
            e = send(g, start, i - start);
        else
            i++;
    }
    memcpy(g->shown + first, g->next + first, count * CELL);
    if (e != OK)
        g->send_all = true;
    else if (count == count_of(g))
        g->send_all = false;
    return e;
}

/* Copies them once, since a program may go on changing them, and checks the copy. */
static Error take(Grid *g, size_t first, size_t count, const void *from)
{
    memcpy(g->next + first, from, count * CELL);
    for (size_t i = first; i < first + count; i++)
        if (g->next[i].ink > MOST_COLOR || g->next[i].paper > MOST_COLOR)
            return ERROR_BAD_REQUEST;
    return OK;
}

Error text_show_cursor(void)
{
    Device *d = screen_showing_text();

    if (!d)
        return OK;
    return screen_driver_answer(graphics_place_cursor(d, screen_state.cursor_column, screen_state.cursor_row,
                                                      screen_state.cursor_visible));
}

Error text_show_all(void)
{
    memcpy(grid->next, grid->shown, count_of(grid) * CELL);
    grid->send_all = true;
    Error e = send_changes(grid, 0, count_of(grid));
    return e == OK ? text_show_cursor() : e;
}

/* ---- The functions of the resource ---- */

static Error flush(Resource *resource)
{
    Grid *g = (Grid *)resource;

    lock(&screen_lock);
    Error e = g->replaced ? ERROR_GONE : take(g, 0, count_of(g), g->cells);
    if (e == OK) {
        screen_state.flushes++;
        e = send_changes(g, 0, count_of(g));
    }
    unlock(&screen_lock);
    return e;
}

static Error read_at(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    Grid *g = (Grid *)resource;

    *got = 0;
    lock(&screen_lock);
    Error e = g->replaced ? ERROR_GONE : OK;
    if (e == OK && position < count_of(g) * CELL) {
        size_t left = count_of(g) * CELL - (size_t)position;

        *got = size < left ? size : left;
        memcpy(to, (const char *)g->cells + position, *got);
    }
    unlock(&screen_lock);
    return e;
}

static Error write_cells(Grid *g, uint64_t position, const void *from, size_t size, size_t *written)
{
    const size_t all = count_of(g) * CELL;

    if (g->replaced)
        return ERROR_GONE;
    if (position % CELL != 0 || size % CELL != 0 || position > all || size > all - position)
        return ERROR_BAD_REQUEST;
    size_t first = (size_t)position / CELL, count = size / CELL;
    Error e = take(g, first, count, from);
    if (e != OK)
        return e;
    memcpy(g->cells + first, g->next + first, size);
    *written = size; /* also if the driver then fails */
    return send_changes(g, first, count);
}

static Error write_at(Resource *resource, uint64_t position, const void *from, size_t size, size_t *written)
{
    *written = 0;
    lock(&screen_lock);
    Error e = write_cells((Grid *)resource, position, from, size, written);
    unlock(&screen_lock);
    return e;
}

static Error get_size(Resource *resource, uint64_t *size)
{
    *size = count_of((Grid *)resource) * CELL; /* it never changes */
    return OK;
}

static Error map(Resource *resource, void **memory)
{
    Grid *g = (Grid *)resource;

    lock(&screen_lock);
    Error e = g->replaced ? ERROR_GONE : OK;
    if (e == OK)
        *memory = g->cells;
    unlock(&screen_lock);
    return e;
}

/* ---- Its life ---- */

static void free_grid(Grid *g)
{
    mem_free(g->shown);
    mem_free(g->cells);
    mem_free(g);
}

static void close_grid(Resource *resource)
{
    Grid *g = (Grid *)resource;

    lock(&screen_lock);
    g->used = false;
    if (g->replaced)
        free_grid(g);
    unlock(&screen_lock);
}

static Grid *create_grid(unsigned columns, unsigned rows)
{
    const size_t count = (size_t)columns * rows;
    Grid *g = mem_alloc(sizeof *g);
    TextCell *shown = mem_alloc(2 * count * CELL), *cells = mapping_memory(count * CELL);

    if (!g || !shown || !cells) {
        mem_free(cells);
        mem_free(shown);
        mem_free(g);
        return NULL;
    }
    *g = (Grid){
        .resource = { .type = RESOURCE_BLOCK, .read_at = read_at, .write_at = write_at, .size = get_size,
                      .flush = flush, .map = map, .close = close_grid },
        .columns = columns,
        .rows = rows,
        .cells = cells,
        .shown = shown,
        .next = shown + count,
    };
    for (size_t i = 0; i < count; i++)
        cells[i] = shown[i] = empty_cell;
    return g;
}

static void replace_grid(Grid *new)
{
    Grid *old = grid;

    grid = new;
    if (!old)
        return;
    old->replaced = true;
    if (!old->used) {
        free_grid(old);
        return;
    }
    mem_free(old->shown);
    old->shown = old->next = NULL;
}

Error text_set_size(unsigned columns, unsigned rows, bool *changed)
{
    *changed = false;
    if (grid && grid->columns == columns && grid->rows == rows)
        return OK;
    Grid *new = create_grid(columns, rows);
    *changed = grid || new;
    replace_grid(new);
    return new ? OK : ERROR_NO_MEMORY;
}

Error text_open(Resource **resource)
{
    if (!grid)
        return ERROR_GONE;
    grid->used = true;
    *resource = &grid->resource;
    return OK;
}

uint64_t text_size(void)
{
    return grid ? count_of(grid) * CELL : 0;
}
