/* For the tests of posix.1 that start programs: after posix-compare.h. The program is its own child, by a link that
 * both systems have at the same place, so that the lines are the same. A child is started as: CHILD, a word that says
 * what it does, and more. */
#ifndef POSIX_CHILDREN_H
#define POSIX_CHILDREN_H

#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

#define CHILD "./child"

/* In the folder of compare_begin. children_end goes before compare_end. */
static inline void children_begin(void)
{
#ifdef ON_LINUX
    char itself[300];
    const ssize_t size = readlink("/proc/self/exe", itself, sizeof itself - 1);

    MUST(size > 0);
    itself[size] = '\0';
#else
    const char *itself = ITSELF;

    MUST(chmod(itself, 0755) == 0);
#endif
    MUST(symlink(itself, "child") == 0);
}

static inline void children_end(void)
{
    MUST(unlink("child") == 0);
}

static inline const char *status_text(int status)
{
    static char text[40];

    if (WIFEXITED(status))
        snprintf(text, sizeof text, "result %d", WEXITSTATUS(status));
    else if (WIFSIGNALED(status))
        snprintf(text, sizeof text, "signal %d", WTERMSIG(status));
    else if (WIFSTOPPED(status))
        snprintf(text, sizeof text, "paused by %d", WSTOPSIG(status));
    else
        snprintf(text, sizeof text, WIFCONTINUED(status) ? "continued" : "status %#x", (unsigned)status);
    return text;
}

/* How this child ended, or the error. */
static inline const char *end_of(pid_t child)
{
    int status;

    return waitpid(child, &status, 0) == child ? status_text(status) : error_name();
}

static inline void make_text(const char *path, const char *text, mode_t mode)
{
    const int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    MUST(file >= 0 && write(file, text, strlen(text)) == (ssize_t)strlen(text));
    MUST(close(file) == 0 && chmod(path, mode) == 0);
}

/* What a file has, in one line: `|` for each new line. */
static inline const char *text_of(const char *path)
{
    static char text[240];
    const int file = open(path, O_RDONLY);
    const ssize_t size = read(file, text, sizeof text - 1);

    MUST(file >= 0 && size >= 0 && close(file) == 0);
    text[size] = '\0';
    for (char *at = text; (at = strchr(at, '\n'));)
        *at = '|';
    return text;
}

/* The child's `say`: in its output its arguments, its folder, without what changes from run to run, WORD of its
 * variables, and which numbers it has open. 0, 1 and 2 are always there for us, on /dev/null. */
static inline int child_says(int count, char **args)
{
    char folder[200];

    for (int i = 0; i < count; i++)
        printf("%s ", args[i]);

    const char *word = getenv("WORD"), *last = getcwd(folder, sizeof folder) ? strrchr(folder, '/') : NULL;

    if (last && last[1] && strncmp(last, "/posix-", 7) != 0)
        printf("in %s ", last);
    printf("WORD=%s open", word ? word : "");
    for (int i = 3; i < 20; i++)
        if (fcntl(i, F_GETFD) >= 0)
            printf(" %d", i);
    printf("\n");
    return fflush(stdout) == 0 ? 0 : 99;
}

/* What each child does, by its word. -1: another one. */
static inline int child_acts(int count, char **args)
{
    const char *word = count > 1 ? args[1] : "";
    char piece[4096];
    ssize_t got;

    if (strcmp(word, "exit") == 0)
        exit(atoi(args[2]));
    if (strncmp(word, "say", 3) == 0 || strcmp(word, "./script") == 0) /* this one comes before the word of the test */
        return child_says(count, args);
    if (strcmp(word, "number") == 0) /* whether it has this number */
        return getpid() == atoi(args[2]) ? 0 : 1;
    if (strcmp(word, "cat") == 0) {
        while ((got = read(0, piece, sizeof piece)) > 0)
            if (write(1, piece, (size_t)got) != got)
                return 1;
        return got < 0;
    }
    return -1;
}

#endif
