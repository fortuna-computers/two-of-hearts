/* posix.1: what the computer is, and its limits. */
#include "threads.h"

#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

#define PAGE_BYTES 4096
#define ARGUMENTS_MOST 16384 /* the kernel's, for arguments and variables together */
#define LINKS_MOST 8         /* in one path: as path.c */
#define PASSWD_MEMORY 2048   /* for getpwnam_r: more than the longest path */

#if defined(__riscv)
#define MACHINE "riscv32"
#elif defined(__aarch64__)
#define MACHINE "aarch64"
#elif defined(__x86_64__)
#define MACHINE "x86_64"
#else
#error "uname: what is this processor called?"
#endif

/* ---- Names ---- */

/* The name that the router is told. Without it, the one that it has at first. */
static void read_name(char *name, size_t size)
{
    Database *settings;
    Error e = res2h_db_open("/net/settings", OPEN_READ, &settings, NULL, 0);

    if (e == OK) {
        e = res2h_db_get_text(settings, "name", name, size, NULL);
        res2h_db_close(settings);
    }
    if (e != OK)
        snprintf(name, size, "two-of-hearts");
}

/* No program can ask for the kernel's version, so `release` is always 1. */
PUBLIC int uname(struct utsname *to)
{
    *to = (struct utsname){ .sysname = "TwoOfHearts", .release = "1", .machine = MACHINE, .domainname = "(none)" };
    read_name(to->nodename, sizeof to->nodename);
    return 0;
}

static int give_name(const char *name, char *to, size_t size)
{
    if (strlen(name) >= size)
        return failed(ENAMETOOLONG);
    strcpy(to, name);
    return 0;
}

PUBLIC int gethostname(char *to, size_t size)
{
    struct utsname system;

    uname(&system);
    return give_name(system.nodename, to, size);
}

/* The name is changed in /net/settings. */
PUBLIC int sethostname(const char *name, size_t size)
{
    (void)name, (void)size;
    return failed(EPERM);
}

PUBLIC int getdomainname(char *to, size_t size)
{
    return give_name("(none)", to, size) < 0 ? failed(EINVAL) : 0;
}

PUBLIC long gethostid(void)
{
    return 0;
}

/* ---- Limits ---- */

PUBLIC int getpagesize(void)
{
    return PAGE_BYTES;
}

PUBLIC int getdtablesize(void)
{
    return DESCRIPTORS_MOST;
}

/* What isn't there, or has no limit, is -1 without an error. */
PUBLIC long sysconf(int name)
{
    switch (name) {
    /* How much. */
    case _SC_ARG_MAX: return ARGUMENTS_MOST;
    case _SC_OPEN_MAX: return DESCRIPTORS_MOST;
    case _SC_PAGESIZE: return PAGE_BYTES;
    case _SC_CLK_TCK: return 100;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN: return 2;
    case _SC_IOV_MAX: return IOV_MAX;
    case _SC_LINE_MAX: return LINE_MAX;
    case _SC_HOST_NAME_MAX: return HOST_NAME_MAX;
    case _SC_LOGIN_NAME_MAX: return LOGIN_NAME_MAX;
    case _SC_TTY_NAME_MAX: return TTY_NAME_MAX;
    case _SC_TZNAME_MAX: return TZNAME_MAX;
    case _SC_NGROUPS_MAX: return NGROUPS_MAX;
    case _SC_SYMLOOP_MAX: return LINKS_MOST;
    case _SC_RE_DUP_MAX: return RE_DUP_MAX;
    case _SC_COLL_WEIGHTS_MAX: return COLL_WEIGHTS_MAX;
    case _SC_EXPR_NEST_MAX: return EXPR_NEST_MAX;
    case _SC_BC_BASE_MAX: return BC_BASE_MAX;
    case _SC_BC_DIM_MAX: return BC_DIM_MAX;
    case _SC_BC_SCALE_MAX: return BC_SCALE_MAX;
    case _SC_BC_STRING_MAX: return BC_STRING_MAX;
    case _SC_GETPW_R_SIZE_MAX:
    case _SC_GETGR_R_SIZE_MAX: return PASSWD_MEMORY;
    case _SC_RTSIG_MAX: return SIGRTMAX - SIGRTMIN + 1;
    case _SC_NZERO: return NZERO;
    case _SC_MINSIGSTKSZ: return MINSIGSTKSZ;
    case _SC_SIGSTKSZ: return SIGSTKSZ;
    case _SC_THREAD_THREADS_MAX: return THREADS_MOST;
    case _SC_SEM_VALUE_MAX: return SEM_VALUE_MAX;
    case _SC_THREAD_KEYS_MAX: return PTHREAD_KEYS_MAX;
    case _SC_THREAD_DESTRUCTOR_ITERATIONS: return PTHREAD_DESTRUCTOR_ITERATIONS;
    case _SC_THREAD_STACK_MIN: return PTHREAD_STACK_MIN;
    /* What there is. */
    case _SC_VERSION:
    case _SC_2_VERSION:
    case _SC_2_C_BIND:
    case _SC_FSYNC:
    case _SC_MONOTONIC_CLOCK:
    case _SC_CPUTIME:
    case _SC_THREADS:
    case _SC_THREAD_CPUTIME:
    case _SC_BARRIERS:
    case _SC_READER_WRITER_LOCKS:
    case _SC_SPIN_LOCKS:
    case _SC_SEMAPHORES:
    case _SC_TIMEOUTS:
    case _SC_THREAD_SAFE_FUNCTIONS:
    case _SC_THREAD_ATTR_STACKADDR:
    case _SC_THREAD_ATTR_STACKSIZE:
    case _SC_CLOCK_SELECTION:
    case _SC_SPAWN: return _POSIX_VERSION;
    case _SC_XOPEN_VERSION: return _XOPEN_VERSION;
    case _SC_JOB_CONTROL:
    case _SC_SAVED_IDS:
    case _SC_REGEXP:
    case _SC_SHELL:
    case _SC_2_CHAR_TERM: return 1;
#if LONG_MAX > INT_MAX
    case _SC_V6_LP64_OFF64:
    case _SC_V7_LP64_OFF64: return 1;
    case _SC_V6_ILP32_OFFBIG:
    case _SC_V7_ILP32_OFFBIG: return -1;
#else
    case _SC_V6_ILP32_OFFBIG:
    case _SC_V7_ILP32_OFFBIG: return 1;
    case _SC_V6_LP64_OFF64:
    case _SC_V7_LP64_OFF64: return -1;
#endif
    /* No limit, or not known: how much memory there is no program can ask. */
    case _SC_CHILD_MAX:
    case _SC_STREAM_MAX:
    case _SC_ATEXIT_MAX:
    case _SC_SEM_NSEMS_MAX:
    case _SC_PHYS_PAGES:
    case _SC_AVPHYS_PAGES:
    /* What there isn't, or not yet: 8.3.3 brings sockets, mmap and timers. */
    case _SC_THREAD_PRIORITY_SCHEDULING:
    case _SC_THREAD_PRIO_INHERIT:
    case _SC_THREAD_PRIO_PROTECT:
    case _SC_THREAD_PROCESS_SHARED:
    case _SC_THREAD_SPORADIC_SERVER:
    case _SC_THREAD_ROBUST_PRIO_INHERIT:
    case _SC_THREAD_ROBUST_PRIO_PROTECT:
    case _SC_TIMERS:
    case _SC_TIMER_MAX:
    case _SC_DELAYTIMER_MAX:
    case _SC_IPV6:
    case _SC_RAW_SOCKETS:
    case _SC_SS_REPL_MAX:
    case _SC_MAPPED_FILES:
    case _SC_MEMORY_PROTECTION:
    case _SC_MEMLOCK:
    case _SC_MEMLOCK_RANGE:
    case _SC_SHARED_MEMORY_OBJECTS:
    case _SC_TYPED_MEMORY_OBJECTS:
    case _SC_ADVISORY_INFO:
    case _SC_REALTIME_SIGNALS:
    case _SC_SIGQUEUE_MAX:
    case _SC_PRIORITY_SCHEDULING:
    case _SC_SPORADIC_SERVER:
    case _SC_ASYNCHRONOUS_IO:
    case _SC_PRIORITIZED_IO:
    case _SC_SYNCHRONIZED_IO:
    case _SC_AIO_LISTIO_MAX:
    case _SC_AIO_MAX:
    case _SC_AIO_PRIO_DELTA_MAX:
    case _SC_MESSAGE_PASSING:
    case _SC_MQ_OPEN_MAX:
    case _SC_MQ_PRIO_MAX:
    case _SC_PASS_MAX:
    case _SC_2_C_DEV:
    case _SC_2_FORT_DEV:
    case _SC_2_FORT_RUN:
    case _SC_2_SW_DEV:
    case _SC_2_LOCALEDEF:
    case _SC_2_UPE:
    case _SC_2_PBS:
    case _SC_2_PBS_ACCOUNTING:
    case _SC_2_PBS_LOCATE:
    case _SC_2_PBS_MESSAGE:
    case _SC_2_PBS_TRACK:
    case _SC_2_PBS_CHECKPOINT:
    case _SC_XOPEN_XCU_VERSION:
    case _SC_XOPEN_UNIX:
    case _SC_XOPEN_CRYPT:
    case _SC_XOPEN_ENH_I18N:
    case _SC_XOPEN_SHM:
    case _SC_XOPEN_XPG2:
    case _SC_XOPEN_XPG3:
    case _SC_XOPEN_XPG4:
    case _SC_XOPEN_LEGACY:
    case _SC_XOPEN_REALTIME:
    case _SC_XOPEN_REALTIME_THREADS:
    case _SC_XOPEN_STREAMS:
    case _SC_STREAMS:
    case _SC_XBS5_ILP32_OFF32:
    case _SC_XBS5_ILP32_OFFBIG:
    case _SC_XBS5_LP64_OFF64:
    case _SC_XBS5_LPBIG_OFFBIG:
    case _SC_V6_ILP32_OFF32:
    case _SC_V6_LPBIG_OFFBIG:
    case _SC_V7_ILP32_OFF32:
    case _SC_V7_LPBIG_OFFBIG:
    case _SC_TRACE:
    case _SC_TRACE_EVENT_FILTER:
    case _SC_TRACE_INHERIT:
    case _SC_TRACE_LOG:
    case _SC_TRACE_EVENT_NAME_MAX:
    case _SC_TRACE_NAME_MAX:
    case _SC_TRACE_SYS_MAX:
    case _SC_TRACE_USER_EVENT_MAX: return -1;
    default: return failed(EINVAL);
    }
}

/* All but the folders of programs is empty: a compiler needs no flags for us. */
PUBLIC size_t confstr(int name, char *to, size_t size)
{
    const char *text = name == _CS_PATH ? "/bin" : "";

    if (name < 0 || (name > _CS_POSIX_V7_WIDTH_RESTRICTED_ENVS && name < _CS_POSIX_V6_ILP32_OFF32_CFLAGS) ||
        name > _CS_POSIX_V7_THREADS_LDFLAGS) {
        errno = EINVAL;
        return 0;
    }
    return (size_t)snprintf(to, size, "%s", text) + 1;
}
