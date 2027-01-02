/* posix.1: what musl's glob asks for a path that begins with `~`, when the variable HOME doesn't say it. Nobody is known
 * yet, so nothing matches. Hidden. This file goes when the real ones come (8.3.2.5). */
#include "posix.h"

#include <pwd.h>
#include <unistd.h>

uid_t getuid(void)
{
    return OWNER;
}

int getpwnam_r(const char *name, struct passwd *user, char *memory, size_t size, struct passwd **found)
{
    (void)name, (void)user, (void)memory, (void)size;
    *found = NULL;
    return 0;
}

int getpwuid_r(uid_t number, struct passwd *user, char *memory, size_t size, struct passwd **found)
{
    (void)number, (void)user, (void)memory, (void)size;
    *found = NULL;
    return 0;
}
