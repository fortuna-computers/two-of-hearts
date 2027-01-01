/* base2h: the dates of folders. */
#ifndef BASE2H_DATE_H
#define BASE2H_DATE_H

#include <stdint.h>

/* "2026-12-28T12:34:56.789012Z", with a fraction of 0 to 6 digits, as microseconds since 1970, UTC. A text that is
 * wrong is 0. */
int64_t date_from_text(const char *text);

#endif
