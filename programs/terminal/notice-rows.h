/* How a text is broken into rows. It needs no system: test/pc/notice-rows.c. */
#ifndef TERMINAL_NOTICE_ROWS_H
#define TERMINAL_NOTICE_ROWS_H

#include <stddef.h>

/* The bytes of `text`, UTF-8, that go in its first row, of `width` characters, 1 or more. It ends at a space, unless a
 * word is longer than the row. *next: where the following row begins; `size` when there is none. */
size_t notice_row_size(const char *text, size_t size, int width, size_t *next);

#endif
