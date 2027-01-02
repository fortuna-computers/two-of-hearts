/* posix.1: syslog, in the system's own log, which puts the program's name before each line. */
#include "posix.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#include "../base2h/log.h"

static volatile int lock[1]; /* for these three */
static char name[32];        /* of openlog, cut */
static int options;
static int mask = LOG_UPTO(LOG_DEBUG);

PUBLIC void openlog(const char *wanted, int wanted_options, int facility)
{
    (void)facility;
    __lock(lock);
    snprintf(name, sizeof name, "%s", wanted ? wanted : "");
    options = wanted_options;
    __unlock(lock);
}

PUBLIC void closelog(void)
{
}

PUBLIC int setlogmask(int wanted)
{
    __lock(lock);

    const int before = mask;

    if (wanted)
        mask = wanted;
    __unlock(lock);
    return before;
}

/* "ident: [pid] ", or what there is of it. Returns the options. false: this level isn't wanted. */
static bool make_begin(int level, char *begin, size_t size, int *what)
{
    char number[16] = "";

    __lock(lock);

    const bool wanted = mask & LOG_MASK(LOG_PRI(level));

    *what = options;
    if (options & LOG_PID)
        snprintf(number, sizeof number, "[%d] ", (int)getpid());
    snprintf(begin, size, "%s%s%s", name, *name ? ": " : "", number);
    __unlock(lock);
    return wanted;
}

PUBLIC void vsyslog(int level, const char *format, va_list values)
{
    const int kept_errno = errno; /* for %m */
    char begin[sizeof name + 20], *text, *line;
    int what;

    if (!make_begin(level, begin, sizeof begin, &what))
        return;
    errno = kept_errno;
    if (vasprintf(&text, format, values) >= 0) {
        const size_t length = strlen(text);

        if (length > 0 && text[length - 1] == '\n')
            text[length - 1] = '\0';
        if (asprintf(&line, "%s%s", begin, text) >= 0) {
            b2h_log(line);
            if (what & LOG_PERROR)
                dprintf(STDERR_FILENO, "%s\n", line);
            free(line);
        }
        free(text);
    }
    errno = kept_errno;
}

PUBLIC void syslog(int level, const char *format, ...)
{
    va_list values;

    va_start(values, format);
    vsyslog(level, format, values);
    va_end(values);
}
