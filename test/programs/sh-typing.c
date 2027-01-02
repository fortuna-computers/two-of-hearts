/* The terminal of `sh`, for test/kernel/sh-typing.c: makes a pty, starts /rom/bin/sh in it, types, and looks at each byte
 * that comes. A mistake goes to the log, and ends the program with the line of the source. How the editor draws:
 * test/pc/sh-edit.c. Its argument is the part to do. As /tmp/bin/child, it is what sh starts. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define SOON_MS 20000
#define DRAWN "\r\033[J" /* before each prompt */
#define PROMPT DRAWN "/tmp/typing$ "
#define HOME "/tmp/typing/home"

#define MUST(condition)                    \
    do {                                   \
        if (!(condition))                  \
            give_up(__LINE__, #condition); \
    } while (0)

static char pty[200];
static int keys;
static Stream *screen;
static pid_t sh;
static char unread[16384]; /* what came, and wasn't looked at yet */

static _Noreturn void give_up(int line, const char *what)
{
    static char text[1400];
    int at = snprintf(text, sizeof text, "line %d: not %s. The screen: ", line, what);

    for (const char *c = unread; *c && at < (int)sizeof text - 5; c++)
        at += snprintf(text + at, sizeof text - (size_t)at, *c < ' ' ? "\\%03o" : "%c", *c);
    b2h_log(text);
    _exit(line % 256 ? line % 256 : 1);
}

/* ---- The terminal ---- */

/* A new one for each sh, since the list of the old one still has who was in front. */
static void open_terminal(void)
{
    char path[220];

    if (screen) {
        MUST(close(keys) == 0 && res2h_stream_close(screen) == OK && res2h_remove(pty) == OK);
        *unread = '\0';
    }
    MUST(b2h_pty_create(80, 24, pty, sizeof pty) == OK);
    snprintf(path, sizeof path, "%s/input", pty);
    keys = open(path, O_WRONLY | O_CLOEXEC);
    MUST(keys >= 0);
    snprintf(path, sizeof path, "%s/output", pty);
    MUST(res2h_stream_open(path, OPEN_READ, &screen, 0) == OK);
}

static void type(const char *text)
{
    MUST(write(keys, text, strlen(text)) == (ssize_t)strlen(text));
}

/* False: nothing came for so long. */
static bool read_more(unsigned ms)
{
    const size_t had = strlen(unread);
    size_t got = 0;

    MUST(had < sizeof unread - 1);
    if (res2h_stream_read(screen, unread + had, sizeof unread - 1 - had, &got, ms) != OK)
        return false;
    unread[had + got] = '\0';
    return true;
}

static void take(const char *end)
{
    memmove(unread, end, strlen(end) + 1);
}

/* The next that comes is exactly this. */
#define EXPECT(text) expect(__LINE__, text)
static void expect(int line, const char *text)
{
    while (strlen(unread) < strlen(text) && strncmp(unread, text, strlen(unread)) == 0)
        if (!read_more(SOON_MS))
            give_up(line, text);
    if (strncmp(unread, text, strlen(text)) != 0)
        give_up(line, text);
    take(unread + strlen(text));
}

/* This comes, after anything else. */
#define SKIP_TO(text) skip_to(__LINE__, text)
static void skip_to(int line, const char *text)
{
    char *found;

    while (!(found = strstr(unread, text)))
        if (!read_more(SOON_MS))
            give_up(line, text);
    take(found + strlen(text));
}

/* A line whose echo isn't looked at, and all that comes until the next prompt. */
#define LINE(typed, output) do_line(__LINE__, typed, output, PROMPT)
static void do_line(int line, const char *typed, const char *output, const char *prompt)
{
    type(typed);
    type("\r");
    skip_to(line, "\r\n");
    expect(line, output);
    expect(line, prompt);
}

/* ---- sh ---- */

static void start_sh(void)
{
    posix_spawn_file_actions_t actions;
    char input[220], output[220];

    open_terminal();
    snprintf(input, sizeof input, "%s/input", pty);
    snprintf(output, sizeof output, "%s/output", pty);
    MUST(setenv("TERMINAL", pty, 1) == 0);
    MUST(posix_spawn_file_actions_init(&actions) == 0);
    MUST(posix_spawn_file_actions_addopen(&actions, 0, input, O_RDONLY, 0) == 0);
    MUST(posix_spawn_file_actions_addopen(&actions, 1, output, O_WRONLY, 0) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, 1, 2) == 0);
    MUST(posix_spawn(&sh, "/rom/bin/sh", &actions, NULL, (char *[]){ "sh", NULL }, environ) == 0);
    posix_spawn_file_actions_destroy(&actions);
}

static int end_of_sh(void)
{
    int status;

    MUST(waitpid(sh, &status, 0) == sh && WIFEXITED(status));
    return WEXITSTATUS(status);
}

static void exit_sh(void)
{
    type("exit 0\r");
    SKIP_TO("\r\n");
    MUST(end_of_sh() == 0 && !*unread && !read_more(0));
}

static Database *open_settings(void)
{
    char path[220];
    Database *settings;

    snprintf(path, sizeof path, "%s/settings", pty);
    MUST(res2h_db_open(path, OPEN_READ, &settings, NULL, 0) == OK);
    return settings;
}

/* The first of those that Ctrl-C stops, and how many they are. */
static int in_front(int *count)
{
    Database *settings = open_settings();
    char key[24];
    int64_t number, first = 0;

    for (*count = 0;; (*count)++) {
        snprintf(key, sizeof key, "foreground/%d", *count);
        if (res2h_db_get_int(settings, key, &number) != OK)
            break;
        if (*count == 0)
            first = number;
    }
    res2h_db_close(settings);
    return (int)first;
}

/* Until so many programs hold the terminal, and not this shell, which starts them before it gives it to them. */
static void wait_in_front(int wanted, int shell)
{
    int count, first;

    for (int i = 0; (first = in_front(&count)) == shell || count != wanted; i++) {
        MUST(i < SOON_MS / 5);
        usleep(5000);
    }
    usleep(20000); /* the list can be read a moment before Ctrl-C goes by it */
}

static bool has_setting(const char *key)
{
    Database *settings = open_settings();
    bool value;

    MUST(res2h_db_get_bool(settings, key, &value) == OK);
    res2h_db_close(settings);
    return value;
}

static void write_file(const char *path, const char *text)
{
    const int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    MUST(file >= 0 && write(file, text, strlen(text)) == (ssize_t)strlen(text) && close(file) == 0);
}

/* Starts one with &, which writes nothing, and gives its number. */
static int start_behind(const char *line)
{
    char text[40];
    int number;

    type(line);
    type(" >/dev/null &\r");
    SKIP_TO("\r\n[");
    while (!strstr(unread, "]\r\n"))
        MUST(read_more(SOON_MS));
    number = atoi(unread);
    MUST(number > 0);
    snprintf(text, sizeof text, "%d]\r\n" PROMPT, number);
    EXPECT(text);
    return number;
}

/* What sh says of it once it has ended, before a prompt. Until sh has heard of it, Enter gives only another prompt. */
#define TOLD(number, text) told(__LINE__, number, text)
static void told(int line, int number, const char *text)
{
    char wanted[120];

    snprintf(wanted, sizeof wanted, "[%d] %s\r\n", number, text);
    for (int i = 0; i < 1000; i++) {
        type("\r");
        expect(line, "\r\n");
        while (strlen(unread) < strlen(PROMPT))
            if (!read_more(SOON_MS))
                give_up(line, wanted);
        if (unread[0] == '[') {
            expect(line, wanted);
            expect(line, PROMPT);
            return;
        }
        expect(line, PROMPT);
        usleep(5000);
    }
    give_up(line, wanted);
}

/* ---- The parts ---- */

static void test_keys(void)
{
    start_sh();
    EXPECT(PROMPT);
    MUST(!has_setting("lines") && !has_setting("echo") && has_setting("ctrl_c_as_key"));
    type("echo a");
    EXPECT("echo a"); /* only what was typed */
    type("\r");
    EXPECT("\r\na\r\n" PROMPT);
    LINE("echo ac\033[Db\033[Cd", "abcd\r\n");     /* Left, Right */
    LINE("cho b\033[He\033[Fc", "bc\r\n");         /* Home, End */
    LINE("cho b\001e\005d", "bd\r\n");             /* Ctrl-A, Ctrl-E */
    LINE("\033[A", "bd\r\n");                      /* Up: the last */
    LINE("\033[A\033[A", "bc\r\n");                /* the one before, as the same line isn't kept twice */
    LINE("ne\033[A\033[B\177\177echo n", "n\r\n"); /* Down: back to what was typed. Backspace */
    LINE("echo xa\033[D\033[D\033[3~", "a\r\n");   /* Delete */
    LINE("echo a\033[D\004z", "z\r\n");            /* Ctrl-D in a line: the same */
    LINE("echo a b\033[D\033[D\013", "a\r\n");     /* Ctrl-K */
    LINE("none\025echo u", "u\r\n");               /* Ctrl-U */
    LINE("echo \303\251x\033[D\177o", "ox\r\n");   /* one character of two bytes */
    type("echo l\014"); /* Ctrl-L */
    SKIP_TO("\033[H\033[2J" PROMPT "echo l");
    type("\r");
    EXPECT("\r\nl\r\n" PROMPT);
    do_line(__LINE__, "cd home", "", DRAWN HOME "$ ");
    do_line(__LINE__, "PS1='<\\w> \\$ '", "", DRAWN "<" HOME "> $ ");
    exit_sh();
}

static void test_tab(void)
{
    write_file("one file", "one\n");
    write_file("two", "");
    write_file("twins", "");
    write_file("here", "");
    MUST(chmod("here", 0755) == 0);
    start_sh();
    EXPECT(PROMPT);
    type("cat zz\t"); /* none */
    EXPECT("cat zz\a");
    type("\025echo on\t"); /* one */
    SKIP_TO(PROMPT "echo one\\ file ");
    type("\r");
    EXPECT("\r\none file\r\n" PROMPT);
    type("cat t\t\t\t"); /* several: what they share, the bell, the list */
    EXPECT("cat t" PROMPT "cat tw\a\r\ntwins  two\r\n" PROMPT "cat tw");
    type("o\t");
    EXPECT("o" PROMPT "cat two ");
    type("\025cat ho\t");
    SKIP_TO(PROMPT "cat home/");
    type("\025ech\t"); /* a program of PATH, one of its own commands, and one that is only in this folder */
    SKIP_TO(PROMPT "echo ");
    type("\025job\t");
    SKIP_TO(PROMPT "jobs ");
    type("\025her\t");
    SKIP_TO("her\a");
    type("\025");
    SKIP_TO(PROMPT);
    exit_sh();
}

/* One in front, which Ctrl-C ends. */
static void interrupt_one(int shell, const char *prompt)
{
    type("child wait\r");
    SKIP_TO("\r\n");
    wait_in_front(1, shell);
    type("\003");
    EXPECT("^C\r\n");
    EXPECT(prompt);
}

static void test_ctrl_c(void)
{
    start_sh();
    EXPECT(PROMPT);
    type("none\003");
    EXPECT("none^C\r\n" PROMPT);
    LINE("echo a", "a\r\n");
    MUST(kill(sh, SIGINT) == 0); /* as one that comes between two lines */
    LINE("echo b", "b\r\n");

    const int behind = start_behind("child wait");

    type("child wait | child wait\r");
    SKIP_TO("\r\n");
    wait_in_front(2, sh);
    type("\003");
    EXPECT("^C\r\n" PROMPT);
    LINE("echo $?", "130\r\n");

    char running[60];

    snprintf(running, sizeof running, "[%d] running  child wait\r\n", behind);
    LINE("jobs", running);
    MUST(kill(behind, SIGTERM) == 0);
    TOLD(behind, "terminated  child wait");
    LINE("jobs", "");
    exit_sh();
}

static void test_jobs(void)
{
    static const struct {
        const char *line, *go, *says;
    } each[] = {
        { "child after go-0 0", "go-0", "done" },
        { "child after go-3 3", "go-3", "exit 3" },
        { "child after go-c crash", "go-c", "segmentation fault" },
        { "child after go-p 0 | child after go-p 2", "go-p", "exit 2" },
    };
    int numbers[4];
    char said[100];

    start_sh();
    EXPECT(PROMPT);
    for (int i = 0; i < 4; i++)
        numbers[i] = start_behind(each[i].line);
    for (int i = 0; i < 4; i++) {
        write_file(each[i].go, "");
        snprintf(said, sizeof said, "%s  %s", each[i].says, each[i].line);
        TOLD(numbers[i], said);
    }
    exit_sh();
}

/* Of nine, eight are followed. */
static void test_nine(void)
{
    int numbers[9], at = 0;
    char list[400];

    start_sh();
    EXPECT(PROMPT);
    for (int i = 0; i < 9; i++)
        numbers[i] = start_behind("child wait");
    for (int i = 0; i < 8; i++)
        at += snprintf(list + at, sizeof list - (size_t)at, "[%d] running  child wait\r\n", numbers[i]);
    LINE("jobs", list);
    MUST(kill(numbers[8], SIGTERM) == 0);
    for (int i = 0; kill(numbers[8], 0) == 0; i++) {
        MUST(i < SOON_MS / 5);
        usleep(5000);
    }
    LINE("", "");
    for (int i = 0; i < 8; i++) {
        MUST(kill(numbers[i], SIGTERM) == 0);
        TOLD(numbers[i], "terminated  child wait");
    }
    LINE("jobs", "");
    exit_sh();
}

/* A program that leaves the terminal changed, by a crash or not: the next one finds it right. */
static void test_left(void)
{
    start_sh();
    EXPECT(PROMPT);
    for (int i = 0; i < 2; i++) {
        if (i == 0)
            LINE("child raw crash", "Segmentation fault\r\n");
        else
            LINE("child raw 0", "");
        type("cat\r");
        SKIP_TO("\r\n");
        wait_in_front(1, sh);
        MUST(has_setting("lines") && has_setting("echo") && has_setting("newlines") && !has_setting("ctrl_c_as_key"));
        type("ab\r");
        EXPECT("ab\r\nab\r\n");
        type("\004");
        EXPECT(PROMPT);
    }
    exit_sh();
}

static void test_inside(void)
{
    int count;

    start_sh();
    EXPECT(PROMPT);
    LINE("sh", "");

    const int inner = in_front(&count);

    MUST(count == 1 && inner != sh);
    do_line(__LINE__, "PS1='2> '", "", DRAWN "2> ");
    interrupt_one(inner, DRAWN "2> ");
    MUST(in_front(&count) == inner && count == 1);
    type("a\003");
    EXPECT("a^C\r\n" DRAWN "2> ");
    LINE("exit 4", "");
    MUST(in_front(&count) == sh && count == 1);
    LINE("echo $?", "4\r\n");
    interrupt_one(sh, PROMPT);
    exit_sh();
}

static void test_start(void)
{
    start_sh(); /* without the file */
    EXPECT(PROMPT);
    exit_sh();
    write_file(HOME "/.shrc", "alias e='echo a'\necho 'b\nX=c\ne $X\n");
    start_sh();
    EXPECT("sh: " HOME "/.shrc:2: unterminated '\r\na c\r\n" PROMPT);
    LINE("e d", "a d\r\n");
    exit_sh();
    write_file(HOME "/.shrc", "echo a\nexit 3\necho never\n");
    start_sh();
    EXPECT("a\r\nsh: " HOME "/.shrc:2: exit ignored in .shrc; rest of it skipped\r\n" PROMPT);
    exit_sh();
    write_file(HOME "/.shrc", "child wait\necho never\n");
    start_sh();
    wait_in_front(1, sh);
    type("\003");
    EXPECT("^C\r\nsh: " HOME "/.shrc:1: interrupted; rest of .shrc skipped\r\n" PROMPT);
    exit_sh();
    MUST(unsetenv("HOME") == 0);
    start_sh();
    EXPECT(PROMPT);
    exit_sh();
    MUST(unlink(HOME "/.shrc") == 0);
}

static void test_end(void)
{
    start_sh();
    EXPECT(PROMPT);
    LINE("child exit 7", "");
    type("\004");
    EXPECT("exit\r\n");
    MUST(end_of_sh() == 7);
    start_sh();
    EXPECT(PROMPT);
    type("exit 3\r");
    EXPECT("exit 3\r\n");
    MUST(end_of_sh() == 3);
}

/* ---- What sh starts ---- */

static int end_as(const char *how)
{
    if (strcmp(how, "crash") == 0)
        *(volatile int *)8 = 1;
    return atoi(how);
}

static int child(char **args)
{
    struct termios t;

    if (strcmp(args[1], "wait") == 0)
        for (;;)
            sleep(100);
    if (strcmp(args[1], "after") == 0) { /* a file is there */
        while (access(args[2], F_OK) != 0)
            usleep(10000);
        return end_as(args[3]);
    }
    if (strcmp(args[1], "raw") == 0) {
        if (tcgetattr(0, &t) != 0)
            return 1;
        cfmakeraw(&t);
        if (tcsetattr(0, TCSANOW, &t) != 0)
            return 1;
    }
    return end_as(args[2]); /* raw, exit */
}

int main(int count, char **args)
{
    static const struct {
        const char *name;
        void (*test)(void);
    } parts[] = {
        { "keys", test_keys }, { "tab", test_tab }, { "ctrl-c", test_ctrl_c }, { "jobs", test_jobs }, { "nine", test_nine },
        { "left", test_left }, { "inside", test_inside }, { "start", test_start }, { "end", test_end },
    };

    if (strcmp(args[0], "child") == 0)
        return child(args);
    MUST(count > 1);
    MUST((mkdir("/tmp/typing", 0755) == 0 && mkdir(HOME, 0755) == 0) || errno == EEXIST);
    MUST(chdir("/tmp/typing") == 0 && setenv("HOME", HOME, 1) == 0 && setenv("PATH", "/tmp/bin:/rom/bin", 1) == 0);
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++)
        if (strcmp(args[1], parts[i].name) == 0) {
            parts[i].test();
            return 0;
        }
    return 1;
}
