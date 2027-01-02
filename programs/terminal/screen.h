/* The monitor, for the program `terminal`: the grid of /dev/screen/text, its cursor and its size. What it does:
 * doc/user/terminal.md */
#ifndef TERMINAL_SCREEN_H
#define TERMINAL_SCREEN_H

#include "error.h"
#include "program-types.h" /* Handle */
#include "terminal/terminal.h"

/* Opens it, and finds its size. Nothing shows yet. Without a screen it is OK too, with the size 80x24. */
Error screen_open(void);

/* Turns the text mode on. */
void screen_show(void);

extern int screen_columns, screen_rows;

/* For res2h_wait, to read: ready when the grid may be another one. Then comes screen_open_again. */
Handle *screen_changes(void);

/* The grid and the size of now. All has to be drawn again: what shows of the terminal is forgotten. */
void screen_open_again(void);

/* Of the mouse: one cell, with its two colors exchanged. */
typedef struct {
    int column, row;
    bool visible;
} ScreenPointer;

/* The notice covers the last rows from the next drawing on, in as many as it needs, but at most half of them. What the
 * terminal has there comes back when it goes; "" is none. UTF-8; it must stay as long as it shows. */
void screen_set_notice(const char *notice);

/* Shows what changed in the terminal, which has this size, and the pointer. Without a screen it does nothing. */
void screen_draw(Terminal *terminal, int columns, int rows, ScreenPointer pointer);

#endif
