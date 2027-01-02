/* posix.1: who a thing belongs to, which is always the only user. */
#include "posix.h"

#include <stdlib.h>
#include <unistd.h>

/* -1 leaves it as it is. */
static int check_owner(uid_t user, gid_t group)
{
    const bool is_ours = (user == OWNER || user == (uid_t)-1) && (group == OWNER || group == (gid_t)-1);

    return is_ours ? 0 : failed(EPERM);
}

static int chown_path(const char *path, uid_t user, gid_t group, bool follow)
{
    Thing *thing = find_thing(path, follow);

    if (!thing)
        return -1;
    free(thing);
    return check_owner(user, group);
}

PUBLIC int chown(const char *path, uid_t user, gid_t group)
{
    return chown_path(path, user, group, true);
}

PUBLIC int lchown(const char *path, uid_t user, gid_t group)
{
    return chown_path(path, user, group, false);
}

PUBLIC int fchown(int number, uid_t user, gid_t group)
{
    return descriptor_flags(number) < 0 ? -1 : check_owner(user, group);
}
