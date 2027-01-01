/* Between the files of library/terminal/. */
#ifndef TERMINAL_INSIDE_H
#define TERMINAL_INSIDE_H

#include <vterm.h>

#include "terminal.h"

/* keys.c: what this key sends, through vterm's output. */
void keys_send(VTerm *vterm, const B2hKeyEvent *event);

/* colors.c: the nearest of xterm's 256 that are the same everywhere, 16 to 255. */
uint8_t colors_nearest(uint8_t red, uint8_t green, uint8_t blue);

/* resized.c: after vterm_set_size, puts right what it leaves outside of the new size. */
void resized_repair(VTerm *vterm);

#endif
