/* /net/names: a database about each name or address, which is looked up when it is opened. */
#ifndef NET_NAMES_H
#define NET_NAMES_H

#include "resolver/resource.h"

/* text: "example.com", whose database has `addresses`, or "10.0.0.5", with `name`. Its `opened` tells the answer.
 * ERROR_FILE_BAD_NAME, ERROR_NETWORK_NONE, ERROR_NO_MEMORY. */
Error names_open(const char *text, Resource **resource);

/* The thread `net`: gives up those that take too long. How many ms until the next one, or FOREVER. */
uint32_t names_run(void);

#endif
