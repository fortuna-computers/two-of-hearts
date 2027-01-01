/* base2h: an entry of /net/tcp/connections or /net/udp/connections: a connection, a server or UDP. */
#ifndef BASE2H_NETWORK_ENTRY_H
#define BASE2H_NETWORK_ENTRY_H

#include "../res2h/res2h.h"
#include "network.h"

#define TCP "/net/tcp/connections"
#define UDP "/net/udp/connections"
#define NETWORK_PATH_SIZE 72 /* of an entry or what is in it: "/net/tcp/connections/p2147483647-4294967295/settings" */

/* Creates one in `all`, TCP or UDP, with this text or number in `key`, and opens its `data`. folder: its path. After an
 * error nothing is left. */
Error network_entry_create(const char *all, const char *key, const DbValue *value, unsigned how,
                           char folder[NETWORK_PATH_SIZE], Stream **data);

/* "data" or "settings" of an entry. */
void network_entry_path(const char *folder, const char *inside, char path[NETWORK_PATH_SIZE]);

/* A visitor, whose folder this is. ERROR_FILE_NOT_FOUND: it is gone. ERROR_IN_USE: somebody else has it. */
Error connection_of_visitor(const char *folder, B2hConnection **connection);

#endif
