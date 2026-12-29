# Kshell's editor: the text, the keys and the screen (4.3f)

Goal: the editor as a struct, without files or threads, as `less.c` is. Needs nothing that isn't built. 4.3g makes the command of it.

Decisions: `modules/kernel/kshell.md` "The editor (4.3)".

## Interface (`kshell/editor.c`, `internal.h`)

```c
typedef enum { EDITOR_GOES_ON, EDITOR_SAVE, EDITOR_LEAVE } EditorWish;

typedef struct {
    char *text;               /* on the heap; no zero at the end */
    size_t size, capacity;
    size_t cursor;            /* a byte, where a character begins */
    unsigned wanted_column;   /* for Up and Down */
    size_t top;               /* where the first row that shows begins */
    unsigned left;            /* the first column that shows */
    unsigned line, lines;     /* of the cursor, from 1; all */
    unsigned columns, rows;   /* of the whole screen */
    bool changed, read_only;
    enum { EDITOR_TYPING, EDITOR_SEARCHING, EDITOR_ASKING } mode;
    KshellLine search;
    char *cut;                /* what Ctrl-K took */
    size_t cut_size;
    bool cutting;             /* the last key was Ctrl-K: the next one adds */
    char message[80];         /* until the next key */
} Editor;

void editor_open(Editor *e, const char *name, char *text, size_t size, unsigned columns, unsigned rows); /* text is its own from here on */
void editor_close(Editor *e);
void editor_resize(Editor *e, unsigned columns, unsigned rows);
EditorWish editor_key(Editor *e, KshellKey key);
void editor_go_to_line(Editor *e, unsigned line);
void editor_show(Editor *e);
```

`name` is kept as a pointer, for the last row. Nothing recursive, small local variables.

## Keys

| Key | |
|---|---|
| Arrows, Home, End, Page Up, Page Down | move; Left at the start of a line goes to the end of the one before |
| Backspace, Delete, Enter, Tab | as expected; Tab puts a tab |
| Ctrl-K | cuts the whole line, with its end; several in a row are kept together |
| Ctrl-U | puts what was cut before the cursor's line |
| Ctrl-F | asks what to search, with the last text there; Enter searches after the cursor, and from the top after the end, saying so; Esc leaves. So Ctrl-F, Enter is the next one |
| Ctrl-S | `EDITOR_SAVE` |
| Ctrl-Q | `EDITOR_LEAVE`; with changes it first asks `Leave without saving? y or n` |
| Esc, others | nothing |

- `KEY_SCRIPT` isn't seen here (4.3g).
- **`read_only`**: what would change the text says `read only`.
- Limits: 1 MB (`EDITOR_LONGEST`), and `mem_free_size` must stay over `MEMORY_KEPT_FREE`; else `no more fits`, and nothing changes. The memory grows by half, and at least 4 KB. `mem_alloc` and a copy, if there is no function that grows.
- One array with `memmove`: 1 MB takes a few milliseconds a key on the board. Measure it on the Nano in 4.3g before anything cleverer.
- Line ends stay as they are: Enter puts `\r\n` if the first line of the text ends so; the cursor never stops between the two.

## The screen

- The last row: `/sd/notes.txt * 12:5 of 340  Ctrl-S save, Ctrl-Q leave, Ctrl-F search, Ctrl-K cut, Ctrl-U paste`, `*` with changes; in its place the message, the question or the search. Cut to the width, with the last column empty, as in `less.c`.
- Lines don't wrap. `left` moves by a third of the width when the cursor would leave the screen. A line that goes on to the left or right has `<` or `>` in `COLOR_DIM` in its first or last column.
- A tab goes to the next multiple of 4 columns. Characters that can't be shown are `?`, one column (`cable_can_show`). Control characters too, so nothing of the text can be a color or a code: the rows are written with `view_write`, not with `text_show`.
- All rows are written at each `editor_show`, as `less_show` does, then the cursor is placed with `view_move`. But a key that only changed one row, or only moved the cursor, writes that row and the last one: over the cable a whole screen for each letter is 5 KB. The struct remembers what the last `editor_show` drew: `top`, `left`, and which row changed, or all.

## Tests

`test/kshell/editor.c`, as `test/kshell/less.c`:
- Each key at the start, the middle and the end of the text, of a line and of an empty text; UTF-8 of 1 to 4 bytes; `\r\n`; tabs with Up and Down; the wanted column over short lines.
- Cut one, three, the last without a line end; paste twice, in an empty text.
- Search: found, from the top, not found, empty, across the limits of the screen.
- Leaving with and without changes, y, n and Esc. Read only. 1 MB exactly, and one byte more; no memory.
- The screen: what is drawn for long lines, narrow screens (20x4), after `editor_resize`; that after 10,000 random keys (fixed seed) a drawing by pieces is equal to a whole one, and the text equal to that of a simple model.
- No leaks. `make test-all`.

## Documents

`doc/internals/kernel-kshell.md`: "Parts". Nothing for the user yet. Code map.
