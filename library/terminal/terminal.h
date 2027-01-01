/* The core of a terminal: what a program writes becomes cells to show, and keys become bytes for the program. It opens
 * nothing, and doesn't know where it is shown. Full description: doc/developer/terminal.md
 *
 * It is built into the program that uses it. A terminal is used by one thread at a time. */
#ifndef TERMINAL_TERMINAL_H
#define TERMINAL_TERMINAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base2h/keyboard.h"
#include "error.h"

#define TERMINAL_MAX 1000 /* columns, and rows */

typedef struct Terminal Terminal;

/* Gets what goes to the program: keys, the mouse, and answers to its questions. Called only from inside terminal_write,
 * terminal_key and terminal_mouse, maybe several times in one call. It can't call the terminal. */
typedef void TerminalSend(void *data, const char *bytes, size_t size);

enum { TERMINAL_BOLD = 1, TERMINAL_UNDERLINE = 2, TERMINAL_ITALIC = 4, TERMINAL_STRIKE = 8, TERMINAL_BLINK = 16 };

typedef struct {
    uint32_t character; /* Unicode; a space when empty */
    uint8_t ink, paper; /* 0 to 255, xterm's; 0 to 15 are the ANSI ones */
    uint8_t marks;      /* TERMINAL_BOLD and the others */
} TerminalCell;

typedef struct {
    int column, row; /* from 0 */
    bool visible;
} TerminalCursor;

typedef struct {
    int column, row; /* where the pointer is */
    int button;      /* as in B2hMouseEvent; 0: none, it moved or the wheel turned */
    bool pressed;    /* the button: or else it was released */
    int wheel;       /* 1 up, -1 down */
    unsigned held;   /* B2H_SHIFT and the others */
} TerminalMouse;

/* ERROR_BAD_REQUEST: columns and rows go from 1 to TERMINAL_MAX. After an error it is NULL. */
Error terminal_create(int columns, int rows, TerminalSend *send, void *data, Terminal **terminal);

void terminal_close(Terminal *terminal); /* NULL does nothing */

/* Lines are cut or get more room, and aren't wrapped again. The view goes back to the newest lines. After an error the
 * terminal is as before. */
Error terminal_resize(Terminal *terminal, int columns, int rows);

/* What the program wrote. A code or a character may be split between calls. */
void terminal_write(Terminal *terminal, const char *text, size_t size);

/* Releases and keys that send nothing are ignored. One that sends something takes the view to the newest lines. */
void terminal_key(Terminal *terminal, const B2hKeyEvent *event);

/* false: the program didn't ask for the mouse, and nothing was sent. */
bool terminal_mouse(Terminal *terminal, const TerminalMouse *event);

/* Moves the view through the last 1,000 lines that left the screen: up is positive, and it stops at both ends. 0: to
 * the newest. While the other screen shows, as that of an editor, it does nothing. */
void terminal_look_back(Terminal *terminal, int lines);

/* The view: rows x columns, row after row; good until the next call. */
const TerminalCell *terminal_cells(Terminal *terminal);

/* Not visible when it is below the view. */
void terminal_cursor(Terminal *terminal, TerminalCursor *cursor);

/* The rows of the view that changed since the last time it was asked, all of them at first. false: none. The cursor
 * doesn't count. */
bool terminal_changed(Terminal *terminal, int *first_row, int *last_row);

#endif
