/* posix.1: who uses the computer: one user and one group, both `user` with the number OWNER. */
#include "posix.h"

#include <grp.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char user_name[] = "user", password[] = "x", nothing[] = "", shell[] = "/bin/sh";

/* ---- The numbers ---- */

PUBLIC uid_t getuid(void)
{
    return OWNER;
}

PUBLIC uid_t geteuid(void)
{
    return OWNER;
}

PUBLIC gid_t getgid(void)
{
    return OWNER;
}

PUBLIC gid_t getegid(void)
{
    return OWNER;
}

PUBLIC int getresuid(uid_t *real, uid_t *effective, uid_t *saved)
{
    *real = *effective = *saved = OWNER;
    return 0;
}

PUBLIC int getresgid(gid_t *real, gid_t *effective, gid_t *saved)
{
    *real = *effective = *saved = OWNER;
    return 0;
}

PUBLIC int getgroups(int room, gid_t groups[])
{
    if (room < 0)
        return failed(EINVAL);
    if (room > 0)
        groups[0] = OWNER;
    return 1;
}

PUBLIC int issetugid(void)
{
    return 0;
}

/* ---- Becoming another one ---- */

static int become(unsigned number)
{
    return number == OWNER ? 0 : failed(EPERM);
}

/* -1 leaves that one as it is. */
static int become_each(unsigned real, unsigned effective, unsigned saved)
{
    const unsigned same = -1u;

    return (real == same || real == OWNER) && (effective == same || effective == OWNER) &&
                   (saved == same || saved == OWNER) ? 0 : failed(EPERM);
}

PUBLIC int setuid(uid_t user)
{
    return become(user);
}

PUBLIC int seteuid(uid_t user)
{
    return become(user);
}

PUBLIC int setgid(gid_t group)
{
    return become(group);
}

PUBLIC int setegid(gid_t group)
{
    return become(group);
}

PUBLIC int setreuid(uid_t real, uid_t effective)
{
    return become_each(real, effective, -1u);
}

PUBLIC int setregid(gid_t real, gid_t effective)
{
    return become_each(real, effective, -1u);
}

PUBLIC int setresuid(uid_t real, uid_t effective, uid_t saved)
{
    return become_each(real, effective, saved);
}

PUBLIC int setresgid(gid_t real, gid_t effective, gid_t saved)
{
    return become_each(real, effective, saved);
}

PUBLIC int setgroups(size_t count, const gid_t *groups)
{
    (void)count, (void)groups;
    return failed(EPERM);
}

PUBLIC int initgroups(const char *user, gid_t group)
{
    (void)user, (void)group;
    return failed(EPERM);
}

/* ---- The name ---- */

PUBLIC char *getlogin(void)
{
    return user_name;
}

PUBLIC int getlogin_r(char *name, size_t size)
{
    if (size < sizeof user_name)
        return ERANGE;
    strcpy(name, user_name);
    return 0;
}

/* ---- pwd.h ---- */

static const char *home(void)
{
    const char *found = getenv("HOME");

    return found && *found ? found : "/home";
}

/* Only the home needs memory: the rest never changes. */
static int describe_user(struct passwd *user, char *memory, size_t size, struct passwd **found)
{
    const char *where = home();

    if (strlen(where) >= size)
        return ERANGE;
    *user = (struct passwd){ .pw_name = user_name, .pw_passwd = password, .pw_uid = OWNER, .pw_gid = OWNER,
                             .pw_gecos = nothing, .pw_dir = strcpy(memory, where), .pw_shell = shell };
    *found = user;
    return 0;
}

PUBLIC int getpwuid_r(uid_t number, struct passwd *user, char *memory, size_t size, struct passwd **found)
{
    *found = NULL;
    return number == OWNER ? describe_user(user, memory, size, found) : 0;
}

PUBLIC int getpwnam_r(const char *name, struct passwd *user, char *memory, size_t size, struct passwd **found)
{
    *found = NULL;
    return strcmp(name, user_name) == 0 ? describe_user(user, memory, size, found) : 0;
}

/* Good until the next one. */
static struct passwd *kept_user(void)
{
    static struct passwd user;
    static char *memory;
    struct passwd *found = NULL;
    const size_t size = strlen(home()) + 1;
    char *larger = realloc(memory, size);

    if (!larger)
        return NULL;
    memory = larger;
    describe_user(&user, memory, size, &found);
    return found;
}

PUBLIC struct passwd *getpwuid(uid_t number)
{
    return number == OWNER ? kept_user() : NULL;
}

PUBLIC struct passwd *getpwnam(const char *name)
{
    return strcmp(name, user_name) == 0 ? kept_user() : NULL;
}

static bool user_told, group_told; /* by getpwent and getgrent */

PUBLIC void setpwent(void)
{
    user_told = false;
}

PUBLIC void endpwent(void)
{
    user_told = false;
}

PUBLIC struct passwd *getpwent(void)
{
    if (user_told)
        return NULL;
    user_told = true;
    return kept_user();
}

/* ---- grp.h ---- */

static char *no_members[] = { NULL }; /* who has it as the first group isn't in the list, as in Linux */

/* It needs no memory, since nothing of it changes. */
static int describe_group(struct group *group, struct group **found)
{
    *group = (struct group){ .gr_name = user_name, .gr_passwd = password, .gr_gid = OWNER, .gr_mem = no_members };
    *found = group;
    return 0;
}

PUBLIC int getgrgid_r(gid_t number, struct group *group, char *memory, size_t size, struct group **found)
{
    (void)memory, (void)size;
    *found = NULL;
    return number == OWNER ? describe_group(group, found) : 0;
}

PUBLIC int getgrnam_r(const char *name, struct group *group, char *memory, size_t size, struct group **found)
{
    (void)memory, (void)size;
    *found = NULL;
    return strcmp(name, user_name) == 0 ? describe_group(group, found) : 0;
}

static struct group *kept_group(void)
{
    static struct group group;
    struct group *found;

    describe_group(&group, &found);
    return found;
}

PUBLIC struct group *getgrgid(gid_t number)
{
    return number == OWNER ? kept_group() : NULL;
}

PUBLIC struct group *getgrnam(const char *name)
{
    return strcmp(name, user_name) == 0 ? kept_group() : NULL;
}

PUBLIC void setgrent(void)
{
    group_told = false;
}

PUBLIC void endgrent(void)
{
    group_told = false;
}

PUBLIC struct group *getgrent(void)
{
    if (group_told)
        return NULL;
    group_told = true;
    return kept_group();
}

/* Those of any user: only the one that the caller names. */
PUBLIC int getgrouplist(const char *user, gid_t group, gid_t *groups, int *count)
{
    const int room = *count;

    (void)user;
    *count = 1;
    if (room < 1)
        return -1;
    groups[0] = group;
    return 1;
}
