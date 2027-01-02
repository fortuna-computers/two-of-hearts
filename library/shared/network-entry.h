/* An entry of /net/tcp/connections or /net/udp/connections: a connection, a server or UDP. For the code of a library:
 * doc/internals/net.md, "Creating a connection or server". */
#ifndef SHARED_NETWORK_ENTRY_H
#define SHARED_NETWORK_ENTRY_H

#include <stdint.h>

#include "../res2h/res2h.h"

#define TCP "/net/tcp/connections"
#define UDP "/net/udp/connections"
#define NETWORK_PATH_SIZE 72 /* of an entry or what is in it: "/net/tcp/connections/p2147483647-4294967295/settings" */

/* What is set in a new one. Without `to` and `from`: a server at `port`, 0 for any free one. */
typedef struct {
    const char *to, *from; /* as "10.0.0.5:80"; each can be NULL */
    uint16_t port;
} NetworkEntry;

/* Creates one in `all`, TCP or UDP, and opens its `data`. folder: its path. After an error nothing is left. */
Error network_entry_create(const char *all, const NetworkEntry *wanted, unsigned how, char folder[NETWORK_PATH_SIZE],
                           Stream **data);

/* "data" or "settings" of an entry. */
void network_entry_path(const char *folder, const char *inside, char path[NETWORK_PATH_SIZE]);

/* The folder of an entry of `all`, TCP or UDP, whose `data` was opened by this path. false: it isn't such a path. */
bool network_entry_folder(const char *all, const char *path, char folder[NETWORK_PATH_SIZE]);

/* The next visitor of a server: the folder of its connection, and its address, as in NetworkEntry. address can be NULL. */
#define NETWORK_ADDRESS_SIZE 56 /* "[...]:65535", with an address of at most 45 */
Error network_entry_visitor(Stream *server, char folder[NETWORK_PATH_SIZE], char address[NETWORK_ADDRESS_SIZE],
                            uint32_t limit_ms);

/* The digits, and a final zero, which is where it returns. */
char *write_number(char *to, unsigned number);

#endif
