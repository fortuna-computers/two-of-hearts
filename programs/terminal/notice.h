/* What a computer without a keyboard says to do, from /dev/bluetooth/first_keyboard: doc/internals/bluetooth.md, "The
 * start without a keyboard". It is followed until a keyboard is there, and then never again. */
#ifndef TERMINAL_NOTICE_H
#define TERMINAL_NOTICE_H

#include <stdbool.h>
#include <stdint.h>

#include "program-types.h" /* Handle */

/* The times are those of b2h_clock_uptime. */
void notice_begin(int64_t now);

/* There is a keyboard: what wasn't found until now isn't looked for any more. */
void notice_key_came(void);

/* For res2h_wait, to read: when it is ready comes notice_look. NULL: nothing to wait for. */
Handle *notice_changes(void);

/* When notice_look is due also without that. 0: never. */
int64_t notice_next_try(void);

/* Returns whether the text is another one. */
bool notice_look(int64_t now);

/* "" when there is nothing to say. */
const char *notice_text(void);

#endif
