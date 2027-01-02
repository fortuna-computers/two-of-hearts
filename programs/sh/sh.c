// sh: the Unix shell for ported programs (doc/user/sh.md), from Ace of Clubs. Reads a line, parses
// it (sh_parse.c) and runs each pipeline: built-ins inside the shell,
// programs with posix_spawn. In an interactive shell each pipeline gets
// its own process group, which holds the terminal while it runs, so Ctrl-C
// stops all of it and never the shell, which ignores it. `sh -c` (system()) runs a command
// string non-interactively, with $0, $1... from its arguments, and `sh FILE`
// the lines of a file.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "sh.h"
#include "sh_alias.h"
#include "sh_edit.h"

#define EXIT_CANNOT_RUN 126   // found, but not a program it can run
#define EXIT_NOT_FOUND  127
#define EXIT_INTERRUPTED 130  // Ctrl-C (SIGINT)

// Exit codes of a process that a signal ended (128 + the signal): what sh
// says about them. Ctrl-C (130) and a broken pipe (141) end quietly, as in
// other shells.
static const struct {
    int status;
    const char *message;   // after a foreground command
    const char *job;       // in a background job's end line
} end_messages[] = {
    { 132, "Illegal instruction",      "illegal instruction" },
    { 135, "Bus error",                "bus error" },
    { 136, "Floating point exception", "floating point exception" },
    { 137, "Killed",                   "killed" },
    { 139, "Segmentation fault",       "segmentation fault" },
    { 143, "Terminated",               "terminated" },
};

// The end_messages row for status, or -1.
static int end_message(int status)
{
    for (size_t i = 0; i < sizeof end_messages / sizeof end_messages[0]; i++)
        if (end_messages[i].status == status)
            return (int)i;
    return -1;
}

// The exit code of a process, from what waitpid says.
static int exit_status(int wstatus)
{
    return WIFSIGNALED(wstatus) ? 128 + WTERMSIG(wstatus) : WEXITSTATUS(wstatus);
}

#define EXIT_USAGE      2     // a built-in used wrongly; a syntax error
#define JOBS_MAX        8
#define JOB_TEXT_MAX    60
#define RC_NAME         ".shrc"   // in $HOME, run at start by an interactive sh

extern char **environ;

// A pipeline running in the background.
typedef struct {
    int pgid;                     // 0: a free slot
    int pids[SH_CMDS_MAX];        // 0 once ended
    int count;
    int running;
    int last_pid;                 // its last command: its exit code is the job's
    int status;
    char text[JOB_TEXT_MAX + 1];  // the command line, for `jobs`
} job_t;

// A command with its words expanded.
typedef struct {
    char *argv[SH_WORDS_MAX + 1];
    int argc;
    struct {
        int fd;
        sh_redir_kind_t kind;
        char *file;   // expanded (not for DUP)
        int src;
    } redirs[SH_REDIR_MAX];
    int nredirs;
} expanded_t;

static sh_line_t line;   // the parsed line; large, so not on the stack
static char input[SH_LINE_MAX];
static char expanded_input[SH_LINE_MAX];   // input with its aliases expanded
static sh_aliases_t aliases;
static job_t jobs[JOBS_MAX];
static int last_status;   // $?
static bool interactive;   // stdin is a terminal: prompt, and hand it to each job
static bool exit_asked;    // the exit built-in ran; main returns last_status
static bool interrupted;   // the last foreground pipeline was stopped by Ctrl-C
static bool in_rc;         // running .shrc: stop its line at a Ctrl-C

static const char *lookup(const char *name, void *ctx)
{
    (void)ctx;
    if (strcmp(name, "?") == 0) {
        static char text[12];
        snprintf(text, sizeof text, "%d", last_status);
        return text;
    }
    return getenv(name);
}

// What $ stands for: variables, $0 and the positional parameters (set by
// main: sh -c CMD NAME ARG..., then moved by shift).
static sh_vars_t vars = { .lookup = lookup, .name = "sh" };

// --- Built-ins --------------------------------------------------------------

static int cmd_cd(int argc, char **argv)
{
    if (argc > 2) {
        fprintf(stderr, "usage: cd [DIR]\n");
        return EXIT_USAGE;
    }
    const char *dir = argc == 2 ? argv[1] : getenv("HOME");
    if (dir == NULL)
        dir = "/";
    if (chdir(dir) != 0) {
        fprintf(stderr, "cd: %s: %s\n", dir, strerror(errno));
        return 1;
    }
    return 0;
}

static int cmd_pwd(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        fprintf(stderr, "usage: pwd\n");
        return EXIT_USAGE;
    }
    char cwd[PATH_MAX_SH];
    if (getcwd(cwd, sizeof cwd) == NULL) {
        fprintf(stderr, "pwd: %s\n", strerror(errno));
        return 1;
    }
    printf("%s\n", cwd);
    return 0;
}

static int cmd_exit(int argc, char **argv)
{
    if (argc > 2) {
        fprintf(stderr, "usage: exit [CODE]\n");
        return EXIT_USAGE;
    }
    int code = last_status;
    if (argc == 2) {
        char *end;
        long n = strtol(argv[1], &end, 10);
        if (*argv[1] == '\0' || *end != '\0') {
            fprintf(stderr, "exit: %s: not a number\n", argv[1]);
            return EXIT_USAGE;
        }
        code = (int)(n & 0xff);
    }
    exit_asked = true;
    return code;
}

// shift [N]: drop the first N positional parameters ($2 becomes $1...).
static int cmd_shift(int argc, char **argv)
{
    if (argc > 2) {
        fprintf(stderr, "usage: shift [N]\n");
        return EXIT_USAGE;
    }
    long n = 1;
    if (argc == 2) {
        char *end;
        n = strtol(argv[1], &end, 10);
        if (*argv[1] == '\0' || *end != '\0' || n < 0) {
            fprintf(stderr, "shift: %s: not a number\n", argv[1]);
            return EXIT_USAGE;
        }
    }
    if (n > vars.count) {
        fprintf(stderr, "shift: %ld: more than the %d parameters\n", n, vars.count);
        return 1;
    }
    vars.args += n;
    vars.count -= (int)n;
    return 0;
}

static int cmd_unset(int argc, char **argv)
{
    int status = 0;
    for (int i = 1; i < argc; i++) {
        if (unsetenv(argv[i]) != 0) {
            fprintf(stderr, "unset: %s: not a variable name\n", argv[i]);
            status = 1;
        }
    }
    return status;
}

static int cmd_set(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        fprintf(stderr, "usage: set   (lists the variables; NAME=value sets one)\n");
        return EXIT_USAGE;
    }
    for (char **v = environ; v != NULL && *v != NULL; v++)
        printf("%s\n", *v);
    return 0;
}

static int cmd_jobs(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        fprintf(stderr, "usage: jobs\n");
        return EXIT_USAGE;
    }
    for (int i = 0; i < JOBS_MAX; i++)
        if (jobs[i].pgid != 0)
            printf("[%d] running  %s\n", jobs[i].pgid, jobs[i].text);
    return 0;
}

static int cmd_alias(int argc, char **argv)
{
    if (argc == 1) {
        for (int i = 0; i < SH_ALIAS_MAX; i++)
            if (aliases.items[i].value != NULL)
                sh_alias_print(stdout, aliases.items[i].name, aliases.items[i].value);
        return 0;
    }
    int status = 0;
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq != NULL) {
            *eq = '\0';
            const char *err = sh_alias_set(&aliases, argv[i], eq + 1);
            if (err != NULL) {
                fprintf(stderr, "alias: %s: %s\n", argv[i], err);
                status = 1;
            }
        } else if (sh_alias_get(&aliases, argv[i]) != NULL) {
            sh_alias_print(stdout, argv[i], sh_alias_get(&aliases, argv[i]));
        } else {
            fprintf(stderr, "alias: %s: not found\n", argv[i]);
            status = 1;
        }
    }
    return status;
}

static int cmd_unalias(int argc, char **argv)
{
    if (argc == 1) {
        fprintf(stderr, "usage: unalias NAME...   or   unalias -a\n");
        return EXIT_USAGE;
    }
    if (argc == 2 && strcmp(argv[1], "-a") == 0) {
        sh_alias_clear(&aliases);
        return 0;
    }
    int status = 0;
    for (int i = 1; i < argc; i++) {
        if (!sh_alias_unset(&aliases, argv[i])) {
            fprintf(stderr, "unalias: %s: not found\n", argv[i]);
            status = 1;
        }
    }
    return status;
}

static const struct {
    const char *name;
    int (*run)(int argc, char **argv);
} builtins[] = {
#define BUILTIN(name) { #name, cmd_##name },
    SH_BUILTINS(BUILTIN)
#undef BUILTIN
};

static int (*find_builtin(const char *name))(int, char **)
{
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++)
        if (strcmp(builtins[i].name, name) == 0)
            return builtins[i].run;
    return NULL;
}

// --- Jobs -------------------------------------------------------------------

static void job_text(const sh_pipeline_t *pl, char *out, size_t size)
{
    out[0] = '\0';
    for (int c = 0; c < pl->count; c++) {
        if (c > 0)
            strncat(out, " | ", size - strlen(out) - 1);
        for (int w = 0; w < pl->cmds[c].count; w++) {
            if (w > 0)
                strncat(out, " ", size - strlen(out) - 1);
            strncat(out, pl->cmds[c].words[w], size - strlen(out) - 1);
        }
    }
}

// status: why the last command did not start, when last_pid is 0; the job
// then ends with it, not with "done".
static void add_job(const sh_pipeline_t *pl, int pgid, const int *pids, int count, int last_pid,
                    int status)
{
    printf("[%d]\n", pgid);
    for (int i = 0; i < JOBS_MAX; i++) {
        job_t *job = &jobs[i];
        if (job->pgid != 0)
            continue;
        *job = (job_t){ .pgid = pgid, .count = count, .running = count, .last_pid = last_pid,
                        .status = last_pid == 0 ? status : 0 };
        memcpy(job->pids, pids, (size_t)count * sizeof pids[0]);
        job_text(pl, job->text, sizeof job->text);
        return;
    }
    // Untracked: it still runs, and its end is collected unannounced.
}

static void print_end(const job_t *job)
{
    int m = end_message(job->status);
    if (job->status == 0)
        printf("[%d] done  %s\n", job->pgid, job->text);
    else if (m >= 0)
        printf("[%d] %s  %s\n", job->pgid, end_messages[m].job, job->text);
    else
        printf("[%d] exit %d  %s\n", job->pgid, job->status, job->text);
}

// Collect background processes that ended; announce finished jobs.
static void reap_jobs(void)
{
    int wstatus;
    pid_t pid;
    while ((pid = waitpid(-1, &wstatus, WNOHANG)) > 0) {
        for (int i = 0; i < JOBS_MAX; i++) {
            job_t *job = &jobs[i];
            for (int k = 0; job->pgid != 0 && k < job->count; k++) {
                if (job->pids[k] != pid)
                    continue;
                job->pids[k] = 0;
                job->running--;
                if (pid == job->last_pid)
                    job->status = exit_status(wstatus);
                if (job->running == 0) {
                    print_end(job);
                    job->pgid = 0;
                }
            }
        }
    }
}

// --- Running programs -------------------------------------------------------

// A regular file the user may run (the execute bit).
static bool is_program(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && access(path, X_OK) == 0;
}

// Where the program name is: a name with '/' is a path, otherwise it is
// looked for in each directory of PATH, and put in out. NULL: not found.
static const char *find_program(const char *name, char *out, size_t size)
{
    if (strchr(name, '/') != NULL)
        return name;
    const char *path = getenv("PATH");
    while (path != NULL && *path != '\0') {
        const char *end = strchr(path, ':');
        size_t len = end != NULL ? (size_t)(end - path) : strlen(path);
        int n = snprintf(out, size, "%.*s/%s", (int)len, path, name);
        if (len > 0 && n > 0 && (size_t)n < size && is_program(out))
            return out;
        path = end != NULL ? end + 1 : NULL;
    }
    return NULL;
}

// Why name, the file path, did not start, for the user; returns the exit
// code for it.
static int spawn_failed(const char *name, const char *path, int err)
{
    switch (err) {
    case ENOENT:
        if (access(path, F_OK) == 0)
            fprintf(stderr, "sh: %s: a library or interpreter that it needs is missing (the log names it)\n",
                    name);
        else
            fprintf(stderr, "sh: %s: no such file\n", name);
        return EXIT_NOT_FOUND;
    case EACCES:
        fprintf(stderr, "sh: %s: permission denied (chmod +x %s?)\n", name, name);
        break;
    case ENOEXEC:
        fprintf(stderr, "sh: %s: not a program\n", name);
        break;
    case EAGAIN:
        fprintf(stderr, "sh: %s: too many processes running\n", name);
        break;
    default:
        fprintf(stderr, "sh: %s: %s\n", name, strerror(err));
    }
    return EXIT_CANNOT_RUN;
}

// Start e with fds 0-2 being the shell's fds[0..2], in group pgid
// (0: a new one) when interactive, else in the shell's. Returns its pid, or -1 with *status set (message shown).
static pid_t spawn_cmd(const expanded_t *e, const int fds[3], int pgid, int *status)
{
    char found[PATH_MAX_SH];
    const char *path = find_program(e->argv[0], found, sizeof found);
    if (path == NULL) {
        fprintf(stderr, "sh: %s: command not found\n", e->argv[0]);
        *status = EXIT_NOT_FOUND;
        return -1;
    }
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attr;
    int err = posix_spawn_file_actions_init(&actions);
    if (err != 0) {
        *status = spawn_failed(e->argv[0], path, err);
        return -1;
    }
    err = posix_spawnattr_init(&attr);
    if (err == 0) {
        // The dup2 actions run in order (a source of 0-2 means
        // the child's current fd), so a shell fd 0-2 that another action
        // changes is first copied to a temporary above 2 (`2>&1 >f`).
        int tmp[3] = { -1, -1, -1 };
        for (int n = 0; n < 3 && err == 0; n++) {
            if (fds[n] == n)
                continue;
            int src = fds[n];
            if (src <= 2) {
                tmp[n] = fcntl(src, F_DUPFD_CLOEXEC, 3);
                if (tmp[n] < 0) {
                    err = errno;
                    break;
                }
                src = tmp[n];
            }
            err = posix_spawn_file_actions_adddup2(&actions, src, n);
        }
        // Job control (a group per pipeline) only for a user at a
        // terminal; otherwise everything stays in the shell's group, so a
        // Ctrl-C that stops whoever ran it (system(), a pipeline) stops it all.
        // The shell ignores Ctrl-C, which in Unix a child inherits: not this one.
        if (err == 0 && interactive)
            err = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
        if (err == 0 && interactive)
            err = posix_spawnattr_setpgroup(&attr, pgid);
        if (err == 0 && interactive) {
            sigset_t interrupt;
            sigemptyset(&interrupt);
            sigaddset(&interrupt, SIGINT);
            err = posix_spawnattr_setsigdefault(&attr, &interrupt);
        }
        pid_t pid;
        if (err == 0)
            err = posix_spawn(&pid, path, &actions, &attr, e->argv, environ);
        for (int n = 0; n < 3; n++)
            if (tmp[n] >= 0)
                close(tmp[n]);
        posix_spawnattr_destroy(&attr);
        if (err == 0) {
            posix_spawn_file_actions_destroy(&actions);
            return pid;
        }
    }
    posix_spawn_file_actions_destroy(&actions);
    *status = spawn_failed(e->argv[0], path, err);
    return -1;
}

static void free_expanded(expanded_t *e)
{
    for (int i = 0; i < e->argc; i++)
        free(e->argv[i]);
    for (int i = 0; i < e->nredirs; i++)
        free(e->redirs[i].file);
    memset(e, 0, sizeof *e);
}

// Expand a redirection's file name into *out; false (message shown) when
// it fails or comes out empty.
static bool expand_file(const char *raw, char **out)
{
    if (raw == NULL)
        return true;
    char *words[2];
    int n = sh_expand(raw, &vars, words, 2);
    if (n == SH_EXPAND_NOMEM) {
        fprintf(stderr, "sh: out of memory\n");
        return false;
    }
    if (n == 1 && words[0][0] != '\0') {
        *out = words[0];
        return true;
    }
    for (int i = 0; i < n; i++)
        free(words[i]);
    if (n == 0 || n == 1)
        fprintf(stderr, "sh: %s: empty file name\n", raw);
    else
        fprintf(stderr, "sh: %s: more than one file name\n", raw);
    return false;
}

static bool expand_cmd(const sh_cmd_t *cmd, expanded_t *e)
{
    memset(e, 0, sizeof *e);
    for (int i = 0; i < cmd->count; i++) {
        int n = sh_expand(cmd->words[i], &vars, e->argv + e->argc, SH_WORDS_MAX - e->argc);
        if (n < 0) {
            if (n == SH_EXPAND_NOMEM)
                fprintf(stderr, "sh: out of memory\n");
            else
                fprintf(stderr, "sh: too many words in a command (at most %d)\n", SH_WORDS_MAX);
            return false;
        }
        e->argc += n;
    }
    for (int i = 0; i < cmd->nredirs; i++) {
        const sh_redir_t *r = &cmd->redirs[i];
        e->redirs[e->nredirs].fd = r->fd;
        e->redirs[e->nredirs].kind = r->kind;
        e->redirs[e->nredirs].src = r->src;
        e->nredirs++;   // counted first so free_expanded frees what was expanded
        if (r->kind != SH_REDIR_DUP && !expand_file(r->file, &e->redirs[e->nredirs - 1].file))
            return false;
    }
    return true;
}

// NAME=value on its own: set the variable in the shell's environment, which
// every program it starts gets a copy of.
static int assign(const sh_pipeline_t *pl)
{
    const sh_cmd_t *cmd = &pl->cmds[0];
    for (int i = 0; i < cmd->count; i++) {
        if (sh_assignment(cmd->words[i]) == 0) {
            fprintf(stderr, "sh: NAME=value before a command is not supported yet; "
                    "set it on its own first\n");
            return EXIT_USAGE;
        }
    }
    if (pl->count > 1 || pl->background || cmd->nredirs > 0) {
        fprintf(stderr, "sh: NAME=value can't be piped, redirected or run with &\n");
        return EXIT_USAGE;
    }
    for (int i = 0; i < cmd->count; i++) {
        size_t len = sh_assignment(cmd->words[i]);
        char name[64];
        if (len >= sizeof name) {
            fprintf(stderr, "sh: variable name too long\n");
            return 1;
        }
        memcpy(name, cmd->words[i], len);
        name[len] = '\0';
        char *value = sh_expand_string(cmd->words[i] + len + 1, &vars);
        int failed = value == NULL || setenv(name, value, 1) != 0;
        free(value);
        if (failed) {
            fprintf(stderr, "sh: %s: %s\n", name, strerror(errno));
            return 1;
        }
    }
    return 0;
}

// Open a redirection's file; -1 (message shown) on failure. Like all that the
// shell opens it is O_CLOEXEC: a child gets only its 0-2, or the first
// program of `a | b` would also hold the end that b reads.
static int open_redirect(const char *path, int flags)
{
    int fd = open(path, flags | O_CLOEXEC, 0666);
    if (fd < 0)
        fprintf(stderr, "sh: %s: %s\n", path, strerror(errno));
    return fd;
}

// Start every command of the pipeline, joined by pipes, in one new process
// group. Returns the group (0 if none started); pids[] gets the started
// ones and *last_pid the last command's (0 if it did not start, *status
// then says why). In the background the first one reads nothing of the
// shell's input.
static int start_pipeline(expanded_t *e, int count, bool background, int *pids, int *started,
                          int *last_pid, int *status)
{
    int pgid = 0;
    int in = 0;   // the next command's stdin: the shell's, or the last pipe's read end
    *started = 0;
    *last_pid = 0;
    if (background && (in = open_redirect("/dev/null", O_RDONLY)) < 0) {
        *status = 1;
        return 0;
    }
    for (int i = 0; i < count; i++) {
        int link[2] = { -1, -1 };
        if (i < count - 1 && pipe2(link, O_CLOEXEC) != 0) {
            fprintf(stderr, "sh: pipe: %s\n", strerror(errno));
            *status = 1;
            break;
        }
        int fds[3] = { in, i < count - 1 ? link[1] : 1, 2 };   // the child's 0-2, as shell fds
        int opened[SH_REDIR_MAX], nopened = 0;
        // An empty command is refused before its redirections open, so
        // `$UNSET > file` doesn't truncate the file (`> file` alone is a
        // parse error).
        bool ok = e[i].argc > 0;
        if (!ok) {
            fprintf(stderr, "sh: empty command (its words expanded to nothing)\n");
            *status = EXIT_USAGE;
        } else {
            // Left to right on the table of the child's three fds.
            for (int k = 0; k < e[i].nredirs && ok; k++) {
                int n = e[i].redirs[k].fd;
                int flags = O_RDONLY;
                switch (e[i].redirs[k].kind) {
                case SH_REDIR_DUP:
                    fds[n] = fds[e[i].redirs[k].src];
                    continue;
                case SH_REDIR_WRITE:  flags = O_WRONLY | O_CREAT | O_TRUNC; break;
                case SH_REDIR_APPEND: flags = O_WRONLY | O_CREAT | O_APPEND; break;
                case SH_REDIR_READ:   break;
                }
                int fd = open_redirect(e[i].redirs[k].file, flags);
                if (fd < 0) {
                    ok = false;
                    break;
                }
                opened[nopened++] = fd;
                fds[n] = fd;
            }
            if (!ok)
                *status = 1;
        }
        pid_t pid = -1;
        if (ok)
            pid = spawn_cmd(&e[i], fds, pgid, status);
        if (pid > 0) {
            pids[(*started)++] = pid;
            if (pgid == 0)
                pgid = pid;
            if (i == count - 1)
                *last_pid = pid;
        }
        // The children hold their own copies; the shell keeps none, or a
        // reader would never see end of file.
        for (int k = 0; k < nopened; k++)
            close(opened[k]);
        if (in != 0)
            close(in);
        if (link[1] >= 0)
            close(link[1]);
        in = link[0] >= 0 ? link[0] : 0;
    }
    if (in != 0)
        close(in);
    return pgid;
}

static void run_pipeline(const sh_pipeline_t *pl)
{
    if (sh_assignment(pl->cmds[0].words[0]) > 0) {
        last_status = assign(pl);
        return;
    }
    static expanded_t e[SH_CMDS_MAX];   // large, and no pipeline runs inside another
    bool ok = true;
    for (int i = 0; i < pl->count; i++)
        ok = expand_cmd(&pl->cmds[i], &e[i]) && ok;
    if (!ok) {
        last_status = 1;
        for (int i = 0; i < pl->count; i++)
            free_expanded(&e[i]);
        return;
    }

    int (*builtin)(int, char **) = e[0].argc > 0 ? find_builtin(e[0].argv[0]) : NULL;
    for (int i = 1; i < pl->count && builtin == NULL; i++)
        if (e[i].argc > 0 && find_builtin(e[i].argv[0]) != NULL)
            builtin = find_builtin(e[i].argv[0]);
    if (builtin != NULL) {
        if (pl->count > 1 || pl->background || e[0].nredirs > 0) {
            fprintf(stderr, "sh: built-ins (cd, alias, jobs...) can't be piped, redirected "
                    "or run with &\n");
            last_status = EXIT_USAGE;
        } else {
            fflush(stdout);
            last_status = builtin(e[0].argc, e[0].argv);
            fflush(stdout);
        }
    } else if (pl->count == 1 && e[0].argc == 0 && e[0].nredirs == 0) {
        last_status = 0;   // only empty expansions: nothing to run
    } else {
        int pids[SH_CMDS_MAX], started, last_pid;
        int status = 0;
        struct termios before;   // a program may leave the terminal changed, above all at a crash
        bool put_back = interactive && !pl->background && tcgetattr(0, &before) == 0;
        fflush(stdout);
        int pgid = start_pipeline(e, pl->count, pl->background, pids, &started, &last_pid, &status);
        if (started > 0 && pl->background) {
            add_job(pl, pgid, pids, started, last_pid, status);
        } else if (started > 0) {
            // The pipeline holds the terminal while it runs: Ctrl-C stops it.
            if (interactive)
                tcsetpgrp(0, pgid);
            for (int i = 0; i < started; i++) {
                int wstatus;
                if (waitpid(pids[i], &wstatus, 0) == pids[i] && pids[i] == last_pid)
                    status = exit_status(wstatus);
            }
            if (interactive)
                tcsetpgrp(0, getpgrp());
            if (put_back)
                tcsetattr(0, TCSANOW, &before);
            int m = end_message(status);
            if (last_pid != 0 && m >= 0)
                fprintf(stderr, "%s\n", end_messages[m].message);
            interrupted = last_pid != 0 && status == EXIT_INTERRUPTED;
        }
        last_status = status;
    }
    for (int i = 0; i < pl->count; i++)
        free_expanded(&e[i]);
}

// --- The loop ---------------------------------------------------------------

static void prompt_text(char *prompt, size_t size)
{
    char cwd[PATH_MAX_SH];
    if (getcwd(cwd, sizeof cwd) == NULL)
        strcpy(cwd, "?");
    const char *ps1 = getenv("PS1");
    sh_prompt(ps1 != NULL ? ps1 : "", cwd, prompt, size);
}

static void edit_out(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    write(1, text, len);
}

// Read a line with the line editor: the terminal in raw mode while typing,
// back to line mode while commands run. Without ISIG the editor gets Ctrl-C,
// and clears the line. False at end of input (Ctrl-D, or no terminal any more).
static bool read_line_edited(void)
{
    static sh_edit_t ed;
    static bool ready;
    if (!ready) {
        sh_edit_init(&ed, edit_out, NULL);
        ready = true;
    }
    char prompt[PATH_MAX_SH + 64];
    prompt_text(prompt, sizeof prompt);

    struct termios cooked, raw;
    if (tcgetattr(0, &cooked) != 0) {
        fprintf(stderr, "sh: the terminal: %s\n", strerror(errno));
        return false;
    }
    raw = cooked;
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(0, TCSANOW, &raw);

    fflush(stdout);
    struct winsize ws;
    sh_edit_set_columns(&ed, ioctl(0, TIOCGWINSZ, &ws) == 0 ? ws.ws_col : 0);
    sh_edit_begin(&ed, prompt);
    sh_edit_result_t r = EDIT_MORE;
    while (r == EDIT_MORE) {
        unsigned char c;
        if (read(0, &c, 1) != 1) {
            r = EDIT_EOF;
            break;
        }
        r = sh_edit_key(&ed, c);
    }
    tcsetattr(0, TCSANOW, &cooked);
    if (r == EDIT_EOF)
        return false;
    size_t len = strlen(ed.line);   // at most SH_LINE_MAX - 2: room for '\n'
    memcpy(input, ed.line, len);
    input[len] = '\n';
    input[len + 1] = '\0';
    return true;
}

// Read one line of f into input. One that is too long is skipped, with a
// message, and where names it there, as in run_line. False at end of input.
static bool read_line(FILE *f, const char *where)
{
    if (fgets(input, sizeof input, f) == NULL)
        return false;
    size_t len = strlen(input);
    if (len == sizeof input - 1 && input[len - 1] != '\n') {
        int c;
        while ((c = fgetc(f)) != EOF && c != '\n')
            ;
        fprintf(stderr, "sh: %s%sline too long (at most %d characters)\n", where != NULL ? where : "",
                where != NULL ? ": " : "", SH_LINE_MAX - 2);
        input[0] = '\0';
        last_status = EXIT_USAGE;
    }
    return true;
}

// Expand the aliases in text, parse it and run it. where names the line
// in error messages ("/sd/home/.shrc:3"), or is NULL for a typed line.
static void run_line(const char *text, const char *where)
{
    const char *err = sh_alias_expand(&aliases, text, expanded_input, sizeof expanded_input);
    if (err == NULL)
        err = sh_parse(expanded_input, &line);
    if (err != NULL) {
        if (where != NULL)
            fprintf(stderr, "sh: %s: %s\n", where, err);
        else
            fprintf(stderr, "sh: %s\n", err);
        last_status = EXIT_USAGE;
        return;
    }
    interrupted = false;
    for (int i = 0; i < line.count && !exit_asked && !(in_rc && interrupted); i++)
        run_pipeline(&line.pipelines[i]);
}

// Run $HOME/.shrc line by line, as if typed. It must never keep the user
// from a prompt: a failing line is reported and the next one runs; Ctrl-C
// on a command, or `exit`, skips the rest of the file; a missing file is
// fine.
static void run_rc(void)
{
    const char *home = getenv("HOME");
    if (home == NULL || *home == '\0')
        return;
    char path[PATH_MAX_SH];
    if (snprintf(path, sizeof path, "%s/%s", home, RC_NAME) >= (int)sizeof path) {
        fprintf(stderr, "sh: $HOME/%s: path too long; not run\n", RC_NAME);
        return;
    }
    FILE *f = fopen(path, "re");
    if (f == NULL) {
        if (errno != ENOENT && errno != ENOTDIR)
            fprintf(stderr, "sh: %s: %s\n", path, strerror(errno));
        return;
    }
    in_rc = true;
    char where[PATH_MAX_SH + 12];
    for (int n = 1;; n++) {
        snprintf(where, sizeof where, "%s:%d", path, n);
        if (!read_line(f, where))
            break;
        run_line(input, where);
        if (exit_asked) {
            exit_asked = false;
            fprintf(stderr, "sh: %s: exit ignored in %s; rest of it skipped\n", where, RC_NAME);
            break;
        }
        if (interrupted) {
            fprintf(stderr, "sh: %s: interrupted; rest of %s skipped\n", where, RC_NAME);
            break;
        }
    }
    if (ferror(f))
        fprintf(stderr, "sh: %s: %s\n", path, strerror(errno));
    fclose(f);
    in_rc = false;
}

// sh -c: run the command string, a line at a time, and exit with its last
// status. Not interactive: no prompt, no .shrc, no job control.
static int run_string(const char *text)
{
    while (*text != '\0' && !exit_asked) {
        size_t len = strcspn(text, "\n");
        if (len >= sizeof input) {
            fprintf(stderr, "sh: -c: line too long (at most %d characters)\n", SH_LINE_MAX - 2);
            return EXIT_USAGE;
        }
        memcpy(input, text, len);
        input[len] = '\0';
        run_line(input, NULL);
        reap_jobs();
        text += len;
        if (*text == '\n')
            text++;
    }
    return last_status;
}

// Whether f, just opened, has text: no zero in its first bytes. What can't
// go back to its start, such as a pipe, isn't looked at.
static bool is_text(FILE *f)
{
    char start[256];
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode))
        return true;
    size_t n = fread(start, 1, sizeof start, f);
    rewind(f);
    return memchr(start, '\0', n) == NULL;
}

// sh FILE: run its lines, and exit with the last status, or at `exit`. A
// name without '/' that isn't here is looked for in PATH.
static int run_script(const char *name)
{
    char found[PATH_MAX_SH];
    const char *path = name;
    if (access(name, F_OK) != 0 && (path = find_program(name, found, sizeof found)) == NULL)
        path = name;
    FILE *f = fopen(path, "re");
    if (f == NULL) {
        int err = errno;
        fprintf(stderr, "sh: %s: %s\n", name, err == ENOENT ? "no such file" : strerror(err));
        return err == ENOENT || err == ENOTDIR ? EXIT_NOT_FOUND : EXIT_CANNOT_RUN;
    }
    if (!is_text(f)) {
        fprintf(stderr, "sh: %s: not a script\n", name);
        fclose(f);
        return EXIT_CANNOT_RUN;
    }
    char where[PATH_MAX_SH + 12];
    for (int n = 1; !exit_asked; n++) {
        snprintf(where, sizeof where, "%s:%d", name, n);
        reap_jobs();
        if (!read_line(f, where))
            break;
        run_line(input, where);
    }
    if (ferror(f)) {
        fprintf(stderr, "sh: %s: %s\n", name, strerror(errno));
        last_status = EXIT_CANNOT_RUN;
    }
    fclose(f);
    return last_status;
}

int main(int argc, char **argv)
{
    setenv("PATH", "/rom/bin:/sd/bin", 0);
    if (argc > 0 && argv[0] != NULL)
        vars.name = argv[0];
    // sh -c COMMAND [NAME [ARG...]]: NAME is $0, the ARGs $1, $2...
    if (argc > 1 && strcmp(argv[1], "-c") == 0) {
        if (argc < 3) {
            fprintf(stderr, "sh: -c: a command is needed\n");
            return EXIT_USAGE;
        }
        if (argc > 3) {
            vars.name = argv[3];
            vars.args = argv + 4;
            vars.count = argc - 4;
        }
        return run_string(argv[2]);
    }
    if (argc > 1 && argv[1][0] == '-') {
        fprintf(stderr, "usage: sh [-c COMMAND [NAME [ARG...]] | FILE [ARG...]]\n");
        return EXIT_USAGE;
    }
    // sh FILE [ARG...]: FILE is $0.
    if (argc > 1) {
        vars.name = argv[1];
        vars.args = argv + 2;
        vars.count = argc - 2;
        return run_script(argv[1]);
    }
    interactive = isatty(0);
    if (interactive) {
        setenv("PS1", "\\w$ ", 0);
        // The shell holds the terminal while no program does, and ignores the
        // Ctrl-C that comes between two lines.
        signal(SIGINT, SIG_IGN);
        if (tcsetpgrp(0, getpgrp()) != 0)
            fprintf(stderr, "sh: Ctrl-C won't stop programs: %s\n", strerror(errno));
        run_rc();
    }
    // A program reads what comes after its own line, so nothing of it may
    // wait in a buffer here.
    setvbuf(stdin, NULL, _IONBF, 0);

    for (;;) {
        reap_jobs();
        if (!(interactive ? read_line_edited() : read_line(stdin, NULL)))
            break;
        run_line(input, NULL);
        if (exit_asked)
            return last_status;
    }
    if (interactive)
        printf("exit\n");   // after Ctrl-D, so the next prompt starts on a new line
    return last_status;
}
