/* base2h: the messages of a database's subscription, each of which says only that something changed. */
#ifndef BASE2H_CHANGES_H
#define BASE2H_CHANGES_H

#include <stdint.h>

#include "../res2h/res2h.h"

/* Waits for the first message for up to limit_ms, and takes all that there are. ERROR_TIME_LIMIT: there is none, but
 * with a limit of 0 that is OK too. */
Error changes_take(Stream *changes, uint32_t limit_ms);

#endif
