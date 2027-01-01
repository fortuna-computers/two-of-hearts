/* The lines that left the top of the screen: a ring, each line with its own memory, taken when it comes. */
#include <stdlib.h>

#include "inside.h"

static HistoryLine **place(History *history, int index)
{
    return &history->lines[(history->oldest + index) % HISTORY_LINES];
}

static HistoryLine *take_oldest(History *history)
{
    HistoryLine *line = *place(history, 0);

    history->oldest = (history->oldest + 1) % HISTORY_LINES;
    history->count--;
    return line;
}

HistoryLine *history_add(History *history, int columns)
{
    HistoryLine *line = NULL;

    if (history->count == HISTORY_LINES) {
        line = take_oldest(history);
        if (line->columns != columns) {
            free(line);
            line = NULL;
        }
    }
    while (!line && !(line = malloc(sizeof *line + (size_t)columns * sizeof line->cells[0]))) {
        if (history->count == 0)
            return NULL;
        free(take_oldest(history));
    }
    line->columns = columns;
    *place(history, history->count++) = line;
    return line;
}

const HistoryLine *history_line(History *history, int index)
{
    return *place(history, index);
}

void history_remove_newest(History *history)
{
    free(*place(history, --history->count));
}

void history_clear(History *history)
{
    while (history->count > 0)
        history_remove_newest(history);
}
