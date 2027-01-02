/* posix.1: terminals. One is the folder of a pty (doc/internals/pty.md), with its streams and its settings. What
 * termios has and a pty doesn't is only kept here, for this program. */
#include "terminal.h"

#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "calls.h"
#include "start.h"

typedef struct Terminal {
    struct Terminal *next;
    struct termios kept; /* as the program set it last. With the lock */
    char folder[];
} Terminal;

static volatile int lock[1];
static Terminal *terminals; /* all that this program has used. They stay until it ends */

/* As a new terminal of Linux. */
static const struct termios usual = {
    .c_iflag = ICRNL | IXON,
    .c_oflag = OPOST | ONLCR,
    .c_cflag = B38400 | CS8 | CREAD,
    .c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN,
    .c_cc = { [VINTR] = 'C' & 31, [VQUIT] = '\\' & 31, [VERASE] = 127, [VKILL] = 'U' & 31, [VEOF] = 'D' & 31,
              [VMIN] = 1, [VSTART] = 'Q' & 31, [VSTOP] = 'S' & 31, [VSUSP] = 'Z' & 31, [VREPRINT] = 'R' & 31,
              [VDISCARD] = 'O' & 31, [VWERASE] = 'W' & 31, [VLNEXT] = 'V' & 31 },
    .__c_ispeed = B38400,
    .__c_ospeed = B38400,
};

/* ---- Which one ---- */

Error terminal_settings(const char *folder, unsigned how, Database **settings)
{
    char path[FOLDER_PATH_SIZE];

    if (snprintf(path, sizeof path, "%s/settings", folder) >= (int)sizeof path)
        return ERROR_FILE_NOT_FOUND;
    return res2h_db_open(path, how, settings, NULL, 0);
}

static bool is_terminal(const char *folder)
{
    Database *settings;
    DbType type;

    if (terminal_settings(folder, OPEN_READ, &settings) != OK)
        return false;

    const bool is = res2h_db_get_type(settings, "foreground", &type) == OK;

    res2h_db_close(settings);
    return is;
}

/* NULL: no memory. */
static Terminal *find_or_add(const char *folder)
{
    Terminal *found;

    __lock(lock);
    for (found = terminals; found && strcmp(found->folder, folder) != 0;)
        found = found->next;
    if (!found && (found = malloc(sizeof *found + strlen(folder) + 1))) {
        found->kept = usual;
        strcpy(found->folder, folder);
        found->next = terminals;
        terminals = found;
    }
    __unlock(lock);
    return found;
}

/* The full path that a stream was opened with. */
static bool path_of(Stream *stream, char path[FOLDER_PATH_SIZE])
{
    ResourceInfo info = { .path = path, .path_size = FOLDER_PATH_SIZE };

    *path = '\0';
    return kernel_res_info(stream, &info) == OK && info.type == RESOURCE_STREAM;
}

void *terminal_of(Stream *stream)
{
    char path[FOLDER_PATH_SIZE];
    char *name = path_of(stream, path) ? strrchr(path, '/') : NULL;

    if (!name || (strcmp(name, "/input") != 0 && strcmp(name, "/output") != 0))
        return NULL;
    *name = '\0';
    return is_terminal(path) ? find_or_add(path) : NULL;
}

PUBLIC int isatty(int number)
{
    return descriptor_terminal(number) != NULL;
}

PUBLIC int ttyname_r(int number, char *name, size_t size)
{
    char path[FOLDER_PATH_SIZE];

    if (!descriptor_terminal(number))
        return errno;

    Stream *stream = descriptor_stream(number);

    if (!stream || !path_of(stream, path))
        return ENOTTY;
    if (strlen(path) >= size)
        return ERANGE;
    strcpy(name, path);
    return 0;
}

PUBLIC char *ttyname(int number)
{
    static char name[FOLDER_PATH_SIZE];
    const int error = ttyname_r(number, name, sizeof name);

    if (error)
        errno = error;
    return error ? NULL : name;
}

/* ---- Its settings ---- */

int result_of_settings(Error e)
{
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_NOT_FOUND || e == ERROR_GONE ? failed(EIO) : result_of(e);
}

/* Those that termios has too. */
enum { LINES, ECHOES, CTRL_C_AS_KEY, NEWLINES, VALUES };

static const char *const keys[VALUES] = { "lines", "echo", "ctrl_c_as_key", "newlines" };

static Error read_values(Database *settings, bool values[VALUES])
{
    Error e = OK;

    for (int i = 0; i < VALUES && e == OK; i++)
        e = res2h_db_get_bool(settings, keys[i], &values[i]);
    return e;
}

/* Changes what is different, all at once. */
static Error write_values(Database *settings, const bool wanted[VALUES])
{
    bool values[VALUES];
    bool changes = false;
    Error e = read_values(settings, values);

    for (int i = 0; i < VALUES && e == OK; i++)
        if (values[i] != wanted[i]) {
            e = res2h_db_set_bool(settings, keys[i], wanted[i]);
            changes = true;
        }
    if (e == OK && changes)
        e = res2h_flush(HANDLE(settings), NULL);
    if (e != OK)
        res2h_db_undo(settings);
    return e;
}

static bool makes_newlines(const struct termios *t)
{
    return t->c_oflag & OPOST && t->c_oflag & ONLCR;
}

static void values_from(const struct termios *t, bool values[VALUES])
{
    values[LINES] = t->c_lflag & ICANON;
    values[ECHOES] = t->c_lflag & ECHO;
    values[CTRL_C_AS_KEY] = !(t->c_lflag & ISIG);
    values[NEWLINES] = makes_newlines(t);
}

static void set_flag(tcflag_t *flags, tcflag_t flag, bool on)
{
    *flags = on ? *flags | flag : *flags & ~flag;
}

static void values_into(const bool values[VALUES], struct termios *t)
{
    set_flag(&t->c_lflag, ICANON, values[LINES]);
    set_flag(&t->c_lflag, ECHO, values[ECHOES]);
    set_flag(&t->c_lflag, ISIG, !values[CTRL_C_AS_KEY]);
    if (values[NEWLINES] && !makes_newlines(t)) /* another program changed it */
        t->c_oflag |= OPOST | ONLCR;
    else if (!values[NEWLINES] && makes_newlines(t))
        t->c_oflag &= ~(tcflag_t)OPOST;
}

static struct termios kept_of(Terminal *terminal)
{
    __lock(lock);

    const struct termios kept = terminal->kept;

    __unlock(lock);
    return kept;
}

PUBLIC int tcgetattr(int number, struct termios *to)
{
    Terminal *terminal = descriptor_terminal(number);
    Database *settings;
    bool values[VALUES];

    if (!terminal)
        return -1;

    Error e = terminal_settings(terminal->folder, OPEN_READ, &settings);

    if (e == OK) {
        e = read_values(settings, values);
        res2h_db_close(settings);
    }
    if (e != OK)
        return result_of_settings(e);
    *to = kept_of(terminal);
    values_into(values, to);
    return 0;
}

/* What was typed, and nobody read. */
static int discard_input(const Terminal *terminal)
{
    char path[FOLDER_PATH_SIZE], piece[256];
    Stream *input;
    Error e;

    if (snprintf(path, sizeof path, "%s/input", terminal->folder) >= (int)sizeof path)
        return failed(EIO);
    e = res2h_stream_open(path, OPEN_READ, &input, FOREVER);
    if (e != OK)
        return result_of_settings(e);
    do
        e = res2h_stream_read(input, piece, sizeof piece, NULL, 0);
    while (e == OK || e == ERROR_STREAM_END || e == ERROR_INTERRUPTED); /* the end: a Ctrl-D among the rest */
    res2h_stream_close(input);
    return e == ERROR_TIME_LIMIT ? 0 : result_of_settings(e);
}

PUBLIC int tcsetattr(int number, int when, const struct termios *from)
{
    Terminal *terminal = descriptor_terminal(number);
    Database *settings;
    bool values[VALUES];

    if (!terminal)
        return -1;
    if (when != TCSANOW && when != TCSADRAIN && when != TCSAFLUSH)
        return failed(EINVAL);
    values_from(from, values);

    Error e = terminal_settings(terminal->folder, OPEN_WRITE, &settings);

    if (e == OK) {
        e = write_values(settings, values);
        res2h_db_close(settings);
    }
    if (e != OK)
        return result_of_settings(e);
    __lock(lock);
    terminal->kept = *from;
    __unlock(lock);
    /* After the change, which finishes a line that is still being typed. */
    return when == TCSAFLUSH ? discard_input(terminal) : 0;
}

/* ---- Reading ---- */

static bool reads_lines(const Terminal *terminal)
{
    Database *settings;
    bool lines = true;

    if (terminal_settings(terminal->folder, OPEN_READ, &settings) == OK) {
        res2h_db_get_bool(settings, keys[LINES], &lines);
        res2h_db_close(settings);
    }
    return lines;
}

/* Enter is \r only without ICANON, so ICRNL needs no look at the settings. */
void terminal_reading(void *of, ReadRules *rules)
{
    Terminal *terminal = of;
    const struct termios kept = kept_of(terminal);

    rules->return_as_newline = kept.c_iflag & ICRNL;
    if (kept.c_cc[VMIN] > 0 || reads_lines(terminal))
        return;
    if (kept.c_cc[VTIME] == 0) { /* also with O_NONBLOCK, as in Linux */
        rules->limit = 0;
        rules->is_end_at_limit = true;
    } else if (rules->limit != 0) {
        rules->limit = kept.c_cc[VTIME] * 100u;
        rules->is_end_at_limit = true;
    }
}

/* ---- The size ---- */

PUBLIC int tcgetwinsize(int number, struct winsize *to)
{
    const Terminal *terminal = descriptor_terminal(number);
    Database *settings;
    int64_t columns, rows;

    if (!terminal)
        return -1;

    Error e = terminal_settings(terminal->folder, OPEN_READ, &settings);

    if (e == OK) {
        e = res2h_db_get_int(settings, "columns", &columns);
        if (e == OK)
            e = res2h_db_get_int(settings, "rows", &rows);
        res2h_db_close(settings);
    }
    if (e != OK)
        return result_of_settings(e);
    *to = (struct winsize){ .ws_col = (unsigned short)columns, .ws_row = (unsigned short)rows };
    return 0;
}

PUBLIC int tcsetwinsize(int number, const struct winsize *from)
{
    const Terminal *terminal = descriptor_terminal(number);
    Database *settings;

    if (!terminal)
        return -1;

    Error e = terminal_settings(terminal->folder, OPEN_WRITE, &settings);

    if (e == OK) {
        e = res2h_db_set_int(settings, "columns", from->ws_col);
        if (e == OK)
            e = res2h_db_set_int(settings, "rows", from->ws_row);
        if (e == OK)
            e = res2h_flush(HANDLE(settings), NULL);
        if (e != OK)
            res2h_db_undo(settings);
        res2h_db_close(settings);
    }
    return result_of_settings(e);
}

/* ---- What needs no waiting here ---- */

/* 0 for a terminal, if the argument is right. */
static int nothing_to_do(int number, bool is_right)
{
    return !descriptor_terminal(number) ? -1 : is_right ? 0 : failed(EINVAL);
}

PUBLIC int tcdrain(int number)
{
    pthread_testcancel();
    return nothing_to_do(number, true);
}

PUBLIC int tcsendbreak(int number, int duration)
{
    (void)duration;
    return nothing_to_do(number, true);
}

PUBLIC int tcflow(int number, int action)
{
    return nothing_to_do(number, action == TCOOFF || action == TCOON || action == TCIOFF || action == TCION);
}

PUBLIC int tcflush(int number, int which)
{
    const Terminal *terminal = descriptor_terminal(number);

    if (!terminal || (which != TCIFLUSH && which != TCIOFLUSH))
        return nothing_to_do(number, which == TCOFLUSH);
    return discard_input(terminal);
}

/* ---- The group in front ---- */

PUBLIC int tcsetpgrp(int number, pid_t group)
{
    const Terminal *terminal = descriptor_terminal(number);

    if (!terminal)
        return -1;
    if (group <= 0)
        return failed(EINVAL);
    /* The child itself: it has no number before its exec, and getpid gives the parent's. */
    if (in_child_lines() && group == getpgrp() && new_program_group() == 0)
        return failed(EPERM);
    return foreground_set(terminal->folder, group);
}

PUBLIC pid_t tcgetpgrp(int number)
{
    const Terminal *terminal = descriptor_terminal(number);

    return terminal ? foreground_group(terminal->folder) : -1;
}

PUBLIC pid_t tcgetsid(int number)
{
    return descriptor_terminal(number) ? getsid(0) : -1;
}

/* ---- ioctl ---- */

PUBLIC int ioctl(int number, int request, ...)
{
    va_list more;

    va_start(more, request);

    void *data = va_arg(more, void *);

    va_end(more);
    if (!descriptor_terminal(number))
        return -1;
    switch (request) {
    case TIOCGWINSZ: return tcgetwinsize(number, data);
    case TIOCSWINSZ: return tcsetwinsize(number, data);
    case TCGETS: return tcgetattr(number, data);
    case TCSETS: return tcsetattr(number, TCSANOW, data);
    case TCSETSW: return tcsetattr(number, TCSADRAIN, data);
    case TCSETSF: return tcsetattr(number, TCSAFLUSH, data);
    case TIOCSPGRP: return tcsetpgrp(number, *(const pid_t *)data);
    case TIOCGPGRP: {
        const pid_t group = tcgetpgrp(number);

        if (group < 0)
            return -1;
        *(pid_t *)data = group;
        return 0;
    }
    default: return failed(EINVAL); /* FIONREAD too: the kernel can't say how much there is */
    }
}
