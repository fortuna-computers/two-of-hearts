/* Writing where kshell shows, in colors: what line.c, less.c and editor.c need of it. The program `shell` has these
 * functions of its own, for its terminal. */
#ifndef KSHELL_VIEW_H
#define KSHELL_VIEW_H

#include <stdbool.h>
#include <stddef.h>

/* ---- Colors ---- */

/* The first 8 are the terminal's 30 to 37, the others its 90 to 97. */
typedef enum {
    COLOR_BLACK, COLOR_DARK_RED, COLOR_DARK_GREEN, COLOR_BROWN,
    COLOR_DARK_BLUE, COLOR_DARK_MAGENTA, COLOR_DARK_CYAN, COLOR_LIGHT_GRAY,
    COLOR_DARK_GRAY, COLOR_RED, COLOR_GREEN, COLOR_YELLOW,
    COLOR_BLUE, COLOR_MAGENTA, COLOR_CYAN, COLOR_WHITE,
} KshellColor;

#define COLOR_NORMAL COLOR_LIGHT_GRAY
#define COLOR_TITLE  COLOR_WHITE
#define COLOR_DIM    COLOR_DARK_GRAY
#define COLOR_ERROR  COLOR_RED
#define COLOR_FOUND  COLOR_YELLOW
/* Color never says something alone: the word is there too. */
#define COLOR_GOOD     COLOR_GREEN  /* works, done, connected */
#define COLOR_WARNING  COLOR_YELLOW /* works, but deserves a look */
#define COLOR_PROMPT   COLOR_GREEN
#define COLOR_NAME     COLOR_WHITE  /* what a line is about */
#define COLOR_FOLDER   COLOR_BLUE
#define COLOR_LINK     COLOR_CYAN
#define COLOR_PROGRAM  COLOR_GREEN  /* executable files */
#define COLOR_DEVICE   COLOR_BROWN  /* streams and blocks */
#define COLOR_DATABASE COLOR_MAGENTA
#define COLOR_SOURCE   COLOR_CYAN   /* who wrote a line of the log */

/* ---- view.c ---- */

/* The smaller of the places that told their size. It can change with KEY_NEW_SCREEN. */
unsigned view_columns(void);
unsigned view_rows(void);

/* As those of the cable. */
void view_write(KshellColor color, const char *text, size_t size);
void view_print(KshellColor color, const char *text); /* up to its zero */
void view_move(unsigned column, unsigned row);
void view_restart_line(void);
void view_move_in_line(unsigned column);
void view_clear(void);

/* ---- Text with colors (output.c) ---- */

/* A byte from COLOR_MARK on changes the color of what follows. */
#define COLOR_MARK 0x10
#define COLOR_MARKS 16
static inline bool is_color_mark(char c)
{
    return c >= COLOR_MARK && c < COLOR_MARK + COLOR_MARKS;
}

/* Finds the end of the row of the screen that begins at from, and returns where the next one
 * begins. from isn't the end of the text. */
size_t text_row(const char *text, size_t size, size_t from, unsigned columns, size_t *end);
unsigned text_count_rows(const char *text, size_t size, unsigned columns);

/* Shows this part of a text, in its colors. */
void text_show(const char *text, size_t from, size_t to);

/* Shows its last rows, at most this many. */
void text_show_end(const char *text, size_t size, unsigned columns, unsigned rows);

#endif
