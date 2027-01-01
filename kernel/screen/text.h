/* The grid of characters that programs write, /dev/screen/text, and showing it. All with screen_lock.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_TEXT_H
#define SCREEN_TEXT_H

#include "screen/screen.h"

/* The screen has this size. Another one than before makes a new, empty grid, and who has the old one open gets
 * ERROR_GONE from it. *changed: it did. ERROR_NO_MEMORY: there is no grid now. */
Error text_set_size(unsigned columns, unsigned rows, bool *changed);

/* For a driver whose text mode was just opened, and is empty: all of the text and the cursor. */
Error text_show_all(void);

/* Where the settings say. */
Error text_show_cursor(void);

/* For the folder: ERROR_GONE before the first screen. */
Error text_open(Resource **resource);

uint64_t text_size(void); /* in bytes */

#endif
