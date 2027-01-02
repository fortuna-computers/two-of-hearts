/* Users, the system, priorities, limits and the log of posix.1, compared with Linux (posix-compare.h). Without
 * arguments: all that is compared. With `o`: what only we have. */
#ifndef ON_LINUX
#include "posix-users-linux.h"
#define ITSELF "" /* it never starts itself */
#endif
#include "posix-compare.h"

#include <grp.h>
#include <pwd.h>
#include <sys/resource.h>
#include <sys/times.h>
#include <sys/utsname.h>
#include <syslog.h>
#include <time.h>
#include <utmpx.h>

#define NOBODY "nobody-here"
#define NO_NUMBER 54321

static void users(void)
{
    gid_t groups[4];
    struct passwd user, *found = &user;
    struct group group, *found_group = &group;
    char memory[200];
    volatile int negative = -1; /* or the compiler complains */

    CALL(setuid(getuid()));
    CALL(setuid(NO_NUMBER));
    CALL(seteuid(NO_NUMBER));
    CALL(setgid(getgid()));
    CALL(setgid(NO_NUMBER));
    CALL(setegid(NO_NUMBER));
    CALL(setreuid(-1, geteuid()));
    CALL(setreuid(-1, NO_NUMBER));
    CALL(setregid(NO_NUMBER, -1));
    CALL(setresuid(-1, -1, -1));
    CALL(setresuid(-1, -1, NO_NUMBER));
    CALL(setresgid(getgid(), -1, NO_NUMBER));
    CALL(setgroups(0, NULL));
    CALL(initgroups(NOBODY, NO_NUMBER));
    CALL(getgroups(negative, groups));

    SAY("by name: %d", getpwnam(NOBODY) == NULL);
    SAY("by number: %d", getpwuid(NO_NUMBER) == NULL);
    SAY("by name: %d", getpwnam_r(NOBODY, &user, memory, sizeof memory, &found));
    SAY("none: %d", found == NULL);
    SAY("by number: %d", getpwuid_r(NO_NUMBER, &user, memory, sizeof memory, &found));
    SAY("none: %d", found == NULL);
    SAY("too small: %d", getpwuid_r(getuid(), &user, memory, 1, &found) == ERANGE);
    SAY("none: %d", found == NULL);
    SAY("a group by name: %d", getgrnam(NOBODY) == NULL);
    SAY("a group by number: %d", getgrgid(NO_NUMBER) == NULL);
    SAY("a group by name: %d", getgrnam_r(NOBODY, &group, memory, sizeof memory, &found_group));
    SAY("none: %d", found_group == NULL);
    SAY("a group by number: %d", getgrgid_r(NO_NUMBER, &group, memory, sizeof memory, &found_group));
    SAY("none: %d", found_group == NULL);

    int count = 4;

    CALL(getgrouplist(NOBODY, 77, groups, &count));
    SAY("the groups of nobody: %d, %d", count, (int)groups[0]);
    count = 0;
    CALL(getgrouplist(NOBODY, 77, groups, &count));
    SAY("without room: %d", count);
}

static void system_and_limits(void)
{
    char text[80];
    struct rlimit limit;
    struct rusage used;
    double loads[3];

    CALL(gethostname(text, 1));
    CALL_OURS("-1 EINVAL", getdomainname(text, 1)); /* Linux gives a part of it, in silence */
    CALL(sethostname("x", 1));
    CALL(sysconf(-1));
    CALL(sysconf(9999));
    CALL(sysconf(_SC_CLK_TCK));
    CALL(sysconf(_SC_PAGESIZE));
    CALL(sysconf(_SC_VERSION));
    CALL(sysconf(_SC_IOV_MAX));
    CALL(getpagesize());
    CALL(confstr(9999, NULL, 0));
    MUST(errno == EINVAL);

    CALL(getpriority(9, 0));
    CALL(getpriority(PRIO_PROCESS, 99999999));
    CALL(getpriority(PRIO_PGRP, 99999999));
    CALL(getpriority(PRIO_USER, NO_NUMBER));
    CALL(setpriority(9, 0, 0));
    CALL(setpriority(PRIO_PROCESS, 99999999, 0));
    CALL(setpriority(PRIO_PGRP, 99999999, 0));

    CALL(getrlimit(99, &limit));
    CALL(getrlimit(-1, &limit));
    CALL(getrlimit(RLIMIT_NOFILE, &limit));
    CALL(setrlimit(RLIMIT_NOFILE, &limit));
    limit.rlim_cur = 5;
    limit.rlim_max = 4;
    CALL(setrlimit(RLIMIT_NOFILE, &limit));
    CALL(setrlimit(99, &limit));
    CALL(getrusage(99, &used));
    CALL(getrusage(RUSAGE_CHILDREN, &used));
    SAY("the children: %d", (int)used.ru_utime.tv_sec);
    CALL_OURS("-1", getloadavg(loads, 3)); /* nobody counts */

    CALL(setlogmask(0));
    CALL(setlogmask(LOG_UPTO(LOG_ERR)));
    CALL(setlogmask(0));
}

static int compare(void)
{
    compare_begin();
    users();
    system_and_limits();
    return compare_end();
}

/* ---- Only for us ---- */

#ifndef ON_LINUX

static void our_user(void)
{
    uid_t real, effective, saved;
    gid_t groups[2];
    struct passwd user, *found;
    struct group *group;
    char memory[40];

    MUST(getuid() == 1000 && geteuid() == 1000 && getgid() == 1000 && getegid() == 1000 && issetugid() == 0);
    MUST(getresuid(&real, &effective, &saved) == 0 && real == 1000 && effective == 1000 && saved == 1000);
    MUST(getgroups(0, NULL) == 1 && getgroups(2, groups) == 1 && groups[0] == 1000);
    MUST(strcmp(getlogin(), "user") == 0 && getlogin_r(memory, 4) == ERANGE);
    MUST(getlogin_r(memory, 5) == 0 && strcmp(memory, "user") == 0);

    MUST(setenv("HOME", "/tmp/somewhere", 1) == 0 && (found = getpwnam("user")) != NULL);
    MUST(strcmp(found->pw_dir, "/tmp/somewhere") == 0 && strcmp(found->pw_shell, "/bin/sh") == 0);
    MUST(found->pw_uid == 1000 && found->pw_gid == 1000 && strcmp(found->pw_passwd, "x") == 0);
    MUST(unsetenv("HOME") == 0 && (found = getpwuid(1000)) != NULL && strcmp(found->pw_dir, "/home") == 0);
    MUST(getpwnam_r("user", &user, memory, 5, &found) == ERANGE && found == NULL);
    MUST(getpwnam_r("user", &user, memory, 6, &found) == 0 && found == &user && strcmp(user.pw_dir, "/home") == 0);
    errno = 0;
    MUST(getpwnam(NOBODY) == NULL && getgrgid(0) == NULL && errno == 0);
    for (int i = 0; i < 2; i++) {
        setpwent();
        MUST((found = getpwent()) != NULL && found->pw_uid == 1000 && getpwent() == NULL);
        setgrent();
        MUST((group = getgrent()) != NULL && group->gr_gid == 1000 && getgrent() == NULL);
    }
    MUST((group = getgrnam("user")) != NULL && strcmp(group->gr_name, "user") == 0 && group->gr_mem[0] == NULL);
    setutxent();
    MUST(getutxent() == NULL);
}

static void our_system(void)
{
    struct utsname system;
    char text[80];
    Database *settings;

    MUST(uname(&system) == 0 && strcmp(system.sysname, "TwoOfHearts") == 0 && system.machine[0]);
    MUST(gethostname(text, sizeof text) == 0 && strcmp(text, system.nodename) == 0);
    if (res2h_db_open("/net/settings", OPEN_READ, &settings, NULL, 0) == OK) { /* some tests have no /net */
        MUST(res2h_db_get_text(settings, "name", text, sizeof text, NULL) == OK);
        MUST(res2h_db_close(settings) == OK);
    }
    MUST(strcmp(text, system.nodename) == 0);
    MUST(sysconf(_SC_ARG_MAX) == 16384 && sysconf(_SC_OPEN_MAX) == 1024 && sysconf(_SC_NPROCESSORS_ONLN) == 2);
    errno = 0;
    MUST(sysconf(_SC_AVPHYS_PAGES) == -1 && sysconf(_SC_CHILD_MAX) == -1 && errno == 0);
    MUST(confstr(_CS_PATH, text, sizeof text) == 5 && strcmp(text, "/bin") == 0);
    MUST(confstr(_CS_PATH, text, 3) == 5 && strcmp(text, "/b") == 0);
}

static void our_priorities(void)
{
    MUST(getpriority(PRIO_PROCESS, 0) == 0 && nice(0) == 0);
    MUST(nice(5) == 10 && nice(5) == 10 && getpriority(PRIO_PROCESS, getpid()) == 10);
    MUST(getpriority(PRIO_PGRP, 0) == 10 && getpriority(PRIO_USER, 0) == 10);
    MUST(nice(-20) == -10 && setpriority(PRIO_PGRP, 0, 0) == 0 && getpriority(PRIO_PROCESS, 0) == 0);
    MUST(setpriority(PRIO_USER, 0, 5) == -1 && errno == EPERM);
}

static void our_limits(void)
{
    struct rlimit limit;
    struct rusage used;
    struct tms ticks;
    void *piece;

    MUST(getrlimit(RLIMIT_AS, &limit) == 0 && limit.rlim_cur == RLIM_INFINITY && limit.rlim_max == RLIM_INFINITY);
    limit.rlim_cur = 1; /* less than it has: then it gets no more */
    MUST(setrlimit(RLIMIT_AS, &limit) == 0 && getrlimit(RLIMIT_DATA, &limit) == 0 && limit.rlim_cur == 1);
    MUST((piece = malloc(300000)) == NULL);
    limit.rlim_cur = limit.rlim_max = RLIM_INFINITY;
    MUST(setrlimit(RLIMIT_DATA, &limit) == 0 && (piece = malloc(300000)) != NULL);
    free(piece);
    MUST(getrlimit(RLIMIT_CORE, &limit) == 0 && setrlimit(RLIMIT_CORE, &limit) == 0);
    limit.rlim_cur = 0;
    MUST(setrlimit(RLIMIT_CORE, &limit) == -1 && errno == EPERM);

    /* It works until the kernel has counted some of it. */
    const clock_t start = times(&ticks), used_before = ticks.tms_utime;

    do {
        for (volatile int i = 0; i < 100000; i++)
            ;
        MUST(times(&ticks) - start < 1000);
    } while (ticks.tms_utime - used_before < 3);
    MUST(getrusage(RUSAGE_SELF, &used) == 0); /* again, after the last look at the ticks */
    MUST(used.ru_utime.tv_sec > 0 || used.ru_utime.tv_usec >= 30000);
    MUST(ticks.tms_stime == 0 && ticks.tms_cutime == 0 && times(NULL) >= start + 2);
}

static void our_log(void)
{
    const int file = open("/tmp/syslog-out", O_RDWR | O_CREAT | O_TRUNC, 0644), old = dup(2);
    char text[200] = "", wanted[200];

    MUST(file >= 0 && old >= 0 && dup2(file, 2) == 2);
    openlog("tool", LOG_PID | LOG_PERROR, LOG_MAIL);
    errno = ENOENT;
    syslog(LOG_ERR, "can't open %s: %m\n", "x");
    MUST(errno == ENOENT && setlogmask(LOG_UPTO(LOG_ERR)) == 255);
    syslog(LOG_INFO, "never");
    openlog(NULL, LOG_PERROR, 0);
    syslog(LOG_ERR, "without a name");
    closelog();
    MUST(dup2(old, 2) == 2 && close(old) == 0 && pread(file, text, sizeof text - 1, 0) > 0);
    snprintf(wanted, sizeof wanted, "tool: [%d] can't open x: %s\nwithout a name\n", (int)getpid(), strerror(ENOENT));
    MUST(strcmp(text, wanted) == 0 && close(file) == 0 && unlink("/tmp/syslog-out") == 0);
}

static int only_ours(void)
{
    our_user();
    our_system();
    our_priorities();
    our_limits();
    our_log();
    return 0;
}

#endif

int main(int count, char **args)
{
#ifndef ON_LINUX
    if (count > 1 && *args[1] == 'o')
        return only_ours();
#endif
    (void)count, (void)args;
    return compare();
}
