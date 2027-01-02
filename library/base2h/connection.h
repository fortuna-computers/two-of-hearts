/* base2h: connections, for server.c. */
#ifndef BASE2H_CONNECTION_H
#define BASE2H_CONNECTION_H

#include "network.h"

/* A visitor, the folder of whose entry this is. ERROR_FILE_NOT_FOUND: it is gone. ERROR_IN_USE: somebody else has it. */
Error connection_of_visitor(const char *folder, B2hConnection **connection);

#endif
