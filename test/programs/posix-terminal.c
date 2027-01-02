/* The terminal in posix.1, compared with Linux (posix-compare.h). It asks the other side of the terminal to type, with
 * "\1type 6162\2", or with "later" in place of "type" to do it after 0.3 s, and to change its size, with
 * "\1size 100 30\2", or "resize" to do that after 0.3 s: posix-terminal.py on Linux, and on our system test/kernel/posix-terminal.c, which starts it from
 * /tmp. With a letter: what only we have. */
#ifndef ON_LINUX
#include "posix-terminal-linux.h"
#define ITSELF "/tmp/posix-terminal.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#include <limits.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>

#ifdef ON_LINUX /* its C library hasn't got these two */
static int tcgetwinsize(int terminal, struct winsize *size)
{
    return ioctl(terminal, TIOCGWINSZ, size);
}

static int tcsetwinsize(int terminal, const struct winsize *size)
{
    return ioctl(terminal, TIOCSWINSZ, size);
}
#endif

static int tty;
static struct termios at_start;

/* ---- The other side ---- */

static void ask(int terminal, const char *request)
{
    char text[200];
    const int size = snprintf(text, sizeof text, "\1%s\2", request);

    MUST(write(terminal, text, (size_t)size) == size);
}

static void type_in(int terminal, const char *keys)
{
    char request[200] = "type ";

    for (size_t at = strlen(request); *keys; at += 2)
        snprintf(request + at, sizeof request - at, "%02x", (unsigned char)*keys++);
    ask(terminal, request);
}

static void type(const char *keys)
{
    type_in(tty, keys);
}

/* ---- Reading ---- */

/* The bytes of one read, such as "2: 61 0a". */
static const char *read_text(size_t size)
{
    static char text[100];
    unsigned char bytes[20];

    errno = 0;

    const ssize_t got = read(tty, bytes, size);
    int at;

    if (got < 0)
        return error_name();
    at = snprintf(text, sizeof text, "%d:", (int)got);

    for (ssize_t i = 0; i < got; i++)
        at += snprintf(text + at, sizeof text - (size_t)at, " %02x", bytes[i]);
    return text;
}

/* As many as these, in as many reads as it takes. */
static const char *read_all(size_t size)
{
    static char text[100];
    int at = 0;

    for (size_t i = 0; i < size; i++) {
        unsigned char byte;

        MUST(read(tty, &byte, 1) == 1);
        at += snprintf(text + at, sizeof text - (size_t)at, " %02x", byte);
    }
    return text;
}

static void set_keys(int vmin, int vtime)
{
    struct termios t;

    MUST(tcgetattr(tty, &t) == 0);
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    t.c_cc[VMIN] = (cc_t)vmin;
    t.c_cc[VTIME] = (cc_t)vtime;
    MUST(tcsetattr(tty, TCSANOW, &t) == 0);
}

static void put_back(void)
{
    MUST(tcsetattr(tty, TCSAFLUSH, &at_start) == 0);
}

static int64_t now_ms(void)
{
    struct timespec now;

    MUST(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* ---- What is compared ---- */

static void which(void)
{
    char name[300];
    int ends[2];
    const int file = open("file", O_RDWR | O_CREAT, 0644), null = open("/dev/null", O_RDWR), folder = open(".", O_RDONLY);
    struct termios t;
    struct winsize size;

    MUST(pipe(ends) == 0);
    CALL(isatty(tty));
    CALL(isatty(0)); /* /dev/null */
    CALL(isatty(null));
    CALL(isatty(file));
    CALL(isatty(ends[0]));
    CALL(isatty(ends[1]));
    CALL(isatty(folder));
    CALL(isatty(99));
    CALL(isatty(-1));
    CALL(isatty(file) == 0 && errno == ENOTTY);
    CALL(isatty(folder) == 0 && errno == ENOTTY);
    CALL(isatty(99) == 0 && errno == EBADF);
    CALL(tcgetattr(file, &t));
    CALL(tcgetattr(99, &t));
    CALL(tcsetattr(file, TCSANOW, &t));
    CALL(tcflush(file, TCIFLUSH));
    CALL(tcgetpgrp(file));
    CALL(tcsetpgrp(file, getpgrp()));
    CALL(tcgetwinsize(file, &size));
    CALL(ioctl(file, TIOCGWINSZ, &size));
    CALL(ioctl(99, TIOCGWINSZ, &size));
    CALL(ttyname_r(file, name, sizeof name) == ENOTTY);
    CALL(ttyname_r(99, name, sizeof name) == EBADF);
    CALL(ttyname_r(tty, name, 2) == ERANGE);
    CALL(ttyname(file) == NULL);
    CALL(ttyname(tty) != NULL);
    SAY("ctermid: %s", ctermid(NULL));
    SAY("ctermid: %s", ctermid(name));
    MUST(close(file) == 0 && close(null) == 0 && close(folder) == 0 && close(ends[0]) == 0 && close(ends[1]) == 0);
}

/* /dev/tty, with 0, 1 and 2 in files. */
static void own_terminal(void)
{
    char line[20];
    struct stat info;

    CALL(open("/dev/tty", O_RDWR | O_CREAT | O_EXCL, 0644));

    const int reads = open("/dev/tty", O_RDONLY), writes = open("/dev/tty", O_WRONLY | O_CREAT | O_TRUNC, 0666);

    CALL(isatty(reads));
    CALL(isatty(writes));
    CALL(write(reads, "x", 1));
    CALL(read(writes, line, 1));
    CALL(fcntl(tty, F_GETFL) & O_ACCMODE);
    CALL(fstat(tty, &info));
    CALL(S_ISCHR(info.st_mode));
    CALL(lseek(tty, 0, SEEK_CUR));
    type_in(writes, "one\r");
    CALL(read(reads, line, sizeof line));
    CALL(close(reads));
    CALL(close(writes));
    CALL(close(writes));

    FILE *both = fopen("/dev/tty", "r+");

    MUST(both);
    CALL(isatty(fileno(both)));
    CALL(fputs("\1type 74776f0d\2", both) >= 0); /* "two" and Enter */
    CALL(fflush(both));
    CALL(fgets(line, sizeof line, both) != NULL);
    SAY("fgets: %s", strcmp(line, "two\n") == 0 ? "two" : line);
    CALL(fclose(both));

    const int again = dup(tty);

    CALL(isatty(again));
    CALL(close(again));
    CALL(isatty(tty));
}

static void say_termios(const char *when)
{
    struct termios t;

    MUST(tcgetattr(tty, &t) == 0);
    SAY("%s: i %o o %o c %o l %o", when, (unsigned)t.c_iflag, (unsigned)t.c_oflag,
        (unsigned)(t.c_cflag & (CSIZE | CSTOPB | CREAD | PARENB | PARODD | HUPCL | CLOCAL)), (unsigned)t.c_lflag);
    for (int i = 0; i <= VEOL2; i += 6)
        SAY("%d: %d %d %d %d %d %d", i, t.c_cc[i], t.c_cc[i + 1], t.c_cc[i + 2], t.c_cc[i + 3], t.c_cc[i + 4],
            t.c_cc[i + 5]);
    SAY("speed %d %d", cfgetispeed(&t) == B38400, cfgetospeed(&t) == B38400);
}

static void attributes(void)
{
    static const tcflag_t each[] = { ICANON, ECHO, ISIG, ECHOE, IEXTEN, TOSTOP };
    struct termios t;

    say_termios("at the start");
    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++) {
        t = at_start;
        t.c_lflag ^= each[i];
        CALL(tcsetattr(tty, TCSADRAIN, &t));
        say_termios("one changed");
    }
    t = at_start;
    t.c_oflag &= ~(tcflag_t)ONLCR;
    t.c_cc[VEOF] = 9;
    CALL(tcsetattr(tty, TCSANOW, &t));
    say_termios("without ONLCR");
    t.c_oflag = ONLCR;
    CALL(tcsetattr(tty, TCSANOW, &t));
    say_termios("without OPOST");
    t = at_start;
    cfmakeraw(&t);
    CALL(tcsetattr(tty, TCSAFLUSH, &t));
    say_termios("raw");
    CALL(tcsetattr(tty, 7, &t));
    CALL(ioctl(tty, TCSETS, &at_start));
    say_termios("put back");
    CALL(cfsetospeed(&t, B9600));
    CALL(cfgetospeed(&t) == B9600);
    CALL(tcdrain(tty));
    CALL(tcflow(tty, TCOON));
    CALL(tcflow(tty, 9));
    CALL(tcflush(tty, 9));
    CALL(tcflush(tty, TCOFLUSH));
    put_back();
}

static void lines(void)
{
    type("ab\177c\r");
    SAY("a line: %s", read_text(20));
    type("\4");
    SAY("Ctrl-D: %s", read_text(20));
    type("abc\rd\r");
    SAY("a part: %s", read_text(2));
    SAY("the rest: %s", read_text(20));
    SAY("the next: %s", read_text(20));
    type("one\rtwo\r");
    SAY("one: %s", read_text(20));
    CALL(tcflush(tty, TCIFLUSH));
    type("three\r");
    SAY("after tcflush: %s", read_text(20));
}

static void keys(void)
{
    struct termios t;

    set_keys(1, 0);
    type("a");
    SAY("a key: %s", read_text(20));
    type("\r");
    SAY("Enter: %s", read_text(20));
    type("\4");
    SAY("Ctrl-D: %s", read_text(20));
    type("\33[A");
    SAY("an arrow: %s", read_all(3));
    type("\303\251");
    SAY("UTF-8, in pieces: %s", read_all(2));

    FILE *file = fopen("/dev/tty", "r");

    MUST(file && setvbuf(file, NULL, _IONBF, 0) == 0);
    type("\r");
    CALL(fgetc(file));
    MUST(fclose(file) == 0);

    MUST(tcgetattr(tty, &t) == 0);
    t.c_iflag &= ~(tcflag_t)ICRNL;
    MUST(tcsetattr(tty, TCSANOW, &t) == 0);
    type("\r");
    SAY("Enter without ICRNL: %s", read_text(20));
    put_back();
}

/* Reads until something comes, for the cases that don't wait for it. */
static const char *read_soon(void)
{
    const char *text;

    while (strcmp(text = read_text(20), "0:") == 0)
        usleep(1000);
    return text;
}

static void limits(void)
{
    int64_t begin;

    set_keys(0, 0);
    SAY("VMIN 0, VTIME 0: %s", read_text(20));
    type("b");
    SAY("and a key: %s", read_soon());

    set_keys(0, 2);
    begin = now_ms();
    SAY("VMIN 0, VTIME 2: %s", read_text(20));
    MUST(now_ms() - begin >= 150);
    type("c");
    SAY("and a key: %s", read_soon());

    set_keys(1, 2);
    type("d");
    SAY("VMIN 1, VTIME 2: %s", read_text(20));

    set_keys(1, 0);
    CALL(fcntl(tty, F_SETFL, O_NONBLOCK));
    SAY("O_NONBLOCK, VMIN 1: %s", read_text(20));
    set_keys(0, 2);
    SAY("O_NONBLOCK, VTIME 2: %s", read_text(20));
    set_keys(0, 0);
    SAY("O_NONBLOCK, VMIN 0: %s", read_text(20));
    CALL(fcntl(tty, F_SETFL, 0));

    /* What wasn't read is thrown away. Once the first is here, so are the others, which came with it. */
    set_keys(1, 0);
    type("xyz");
    SAY("the first: %s", read_text(1));
    CALL(tcflush(tty, TCIOFLUSH));
    set_keys(0, 0);
    SAY("after tcflush: %s", read_text(20));
    set_keys(1, 0);
    type("xyz");
    SAY("the first: %s", read_text(1));
    put_back();
    set_keys(0, 0);
    SAY("after TCSAFLUSH: %s", read_text(20));
    put_back();
}

static void sizes(void)
{
    struct winsize size = { 0 };

    CALL(ioctl(tty, TIOCGWINSZ, &size));
    SAY("%d x %d", size.ws_col, size.ws_row);
    ask(tty, "size 100 30");
    do {
        usleep(1000);
        MUST(tcgetwinsize(tty, &size) == 0);
    } while (size.ws_col == 80);
    SAY("%d x %d", size.ws_col, size.ws_row);
    size.ws_col = 70;
    size.ws_row = 20;
    CALL(ioctl(tty, TIOCSWINSZ, &size));
    size.ws_col = 0;
    CALL(tcgetwinsize(tty, &size));
    SAY("%d x %d", size.ws_col, size.ws_row);
    size.ws_col = 80;
    size.ws_row = 24;
    CALL(tcsetwinsize(tty, &size));
}

/* ---- Waiting ---- */

static volatile sig_atomic_t new_sizes;

static void count_size(int number)
{
    (void)number;
    new_sizes = new_sizes + 1;
}

static const char *size_text(void)
{
    static char text[40];
    struct winsize size;

    MUST(tcgetwinsize(tty, &size) == 0);
    snprintf(text, sizeof text, "%d x %d", size.ws_col, size.ws_row);
    return text;
}

/* What the terminal has now, without waiting. */
static const char *poll_now(int number)
{
    static char text[40];
    struct pollfd one = { .fd = number, .events = POLLIN | POLLOUT };
    const int result = poll(&one, 1, 0);

    snprintf(text, sizeof text, "%d%s%s", result, one.revents & POLLIN ? " in" : "", one.revents & POLLOUT ? " out" : "");
    return text;
}

static void waits(void)
{
    struct pollfd one = { .fd = tty, .events = POLLIN };
    const int writes = open("/dev/tty", O_WRONLY);
    char byte;

    SAY("nothing typed: %s", poll_now(tty));
    SAY("only to write: %s", poll_now(writes));
    MUST(close(writes) == 0);
    ask(tty, "later 61"); /* without Enter it is no line yet */
    CALL(poll(&one, 1, 600));
    type("b\r");
    CALL(poll(&one, 1, 5000));
    SAY("a line: %s", poll_now(tty));
    SAY("%s", read_text(20));
    SAY("and then: %s", poll_now(tty));
    set_keys(1, 0);
    ask(tty, "later 63");
    CALL(poll(&one, 1, -1));
    SAY("a key: %s", poll_now(tty));
    SAY("%s", read_text(20));

    MUST(signal(SIGWINCH, count_size) == SIG_DFL);
    new_sizes = 0;
    ask(tty, "resize 101 31");
    CALL(poll(&one, 1, -1));
    SAY("in poll: %d, %s", (int)new_sizes, size_text());
    sigaction(SIGWINCH, &(struct sigaction){ .sa_handler = count_size }, NULL); /* or read would go on */
    ask(tty, "resize 102 32");
    SAY("in read: %s", read_text(20));
    SAY("%d, %s", (int)new_sizes, size_text());
    ask(tty, "resize 103 33");
    for (const int64_t begin = now_ms(); new_sizes < 3;)
        MUST(now_ms() - begin < 10000);
    SAY("while it calculates: %s", size_text());
    ask(tty, "size 103 33");
    CALL(poll(&one, 1, 200));
    SAY("the same size: %d", (int)new_sizes);

    /* As vi waits: a key, and a new size right after it. That one may come between the look at new_sizes and the wait,
     * which then doesn't end, in Linux too: so each wait is short. */
    ask(tty, "later 78");
    ask(tty, "size 80 24");
    const int64_t begin = now_ms();

    for (int keys_seen = 0; keys_seen < 1 || new_sizes < 4;) {
        const int result = poll(&one, 1, 500);

        MUST(now_ms() - begin < 10000 && (result >= 0 || errno == EINTR));
        if (result == 1)
            MUST(read(tty, &byte, 1) == 1 && byte == 'x' && ++keys_seen == 1);
    }
    SAY("a key and a size: %d, %s", (int)new_sizes, size_text());
    signal(SIGWINCH, SIG_DFL);
    ask(tty, "resize 90 25"); /* without a function it ends nothing */
    CALL(poll(&one, 1, 600));
    SAY("without a function: %d, %s", (int)new_sizes, size_text());
    ask(tty, "size 80 24");
    put_back();
}

/* ---- Ctrl-C and groups ---- */

static volatile sig_atomic_t interrupts;

static void count_interrupt(int number)
{
    (void)number;
    interrupts = interrupts + 1;
}

static void wait_interrupts(int wanted)
{
    for (int i = 0; i < 2000 && interrupts < wanted; i++)
        usleep(5000);
    MUST(interrupts == wanted);
}

static void interrupt(void)
{
    struct termios t;

    sigaction(SIGINT, &(struct sigaction){ .sa_handler = count_interrupt }, NULL);
    CALL(tcgetpgrp(tty) == getpgrp());
    type("\3");
    wait_interrupts(1);
    ask(tty, "later 03"); /* when the read waits */
    SAY("Ctrl-C: %s", read_text(20));
    wait_interrupts(2);
    MUST(tcgetattr(tty, &t) == 0);
    t.c_lflag &= ~(tcflag_t)(ISIG | ICANON);
    MUST(tcsetattr(tty, TCSANOW, &t) == 0);
    type("\3");
    SAY("without ISIG: %s", read_text(20));
    SAY("%d", (int)interrupts);
    put_back();
}

/* A child in this group, or one of its own with 0, whose output is this. Returns once it says that it is there. */
static pid_t start_in(pid_t group, const char *word)
{
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    pid_t child;
    int ends[2];
    char byte;

    MUST(pipe2(ends, O_CLOEXEC) == 0);
    MUST(posix_spawn_file_actions_init(&actions) == 0 && posix_spawnattr_init(&attributes) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, ends[1], 1) == 0);
    MUST(posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP) == 0);
    MUST(posix_spawnattr_setpgroup(&attributes, group) == 0);
    MUST(posix_spawn(&child, CHILD, &actions, &attributes, (char *[]){ "child", (char *)word, NULL }, environ) == 0);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    MUST(close(ends[1]) == 0 && read(ends[0], &byte, 1) == 1 && close(ends[0]) == 0);
    return child;
}

/* As a shell does it. */
static void groups(void)
{
    const int before = interrupts;
    const pid_t own = getpgrp();

    signal(SIGTTOU, SIG_IGN); /* in Linux it comes to who changes this from behind */
    CALL(tcsetpgrp(tty, -3));
    CALL_OURS("-1 EINVAL", tcsetpgrp(tty, 0)); /* ESRCH in this Linux */
    CALL_OURS("-1 EPERM", tcsetpgrp(tty, 999999999)); /* the same */
    CALL(tcsetpgrp(tty, own));
    CALL(tcgetsid(tty) == getsid(0));

    const pid_t first = start_in(0, "wait"), second = start_in(first, "wait");

    CALL(tcgetpgrp(tty) == own);
    CALL(tcsetpgrp(tty, first));
    CALL(tcgetpgrp(tty) == first);

    const pid_t third = start_in(first, "wait"); /* in front too, since its group is */

    type("\3");
    SAY("the first: %s", end_of(first));
    SAY("the second: %s", end_of(second));
    SAY("the third: %s", end_of(third));
    SAY("this one: %d", interrupts - before);
    CALL(tcgetpgrp(tty) == own);
    CALL(tcsetpgrp(tty, own));
    CALL(tcgetpgrp(tty) == own);

    /* Behind. */
    const pid_t fourth = start_in(0, "wait"), fifth = start_in(fourth, "wait");

    CALL(tcsetpgrp(tty, fourth));
    CALL(tcsetpgrp(tty, own));
    type("\3");
    wait_interrupts(before + 1);
    CALL(waitpid(fourth, NULL, WNOHANG));
    CALL(waitpid(fifth, NULL, WNOHANG));
    CALL(kill(-fourth, SIGTERM));
    SAY("the fourth: %s", end_of(fourth));
    SAY("the fifth: %s", end_of(fifth));

    /* One that is moved to the group in front. */
    const pid_t sixth = start_in(0, "wait"), seventh = start_in(0, "wait");

    CALL(tcsetpgrp(tty, sixth));
    CALL_OURS("0", setpgid(seventh, sixth)); /* EACCES in Linux, after its exec */
#ifndef ON_LINUX
    type("\3");
#else
    kill(sixth, SIGINT);
    kill(seventh, SIGINT);
#endif
    SAY("the sixth: %s", end_of(sixth));
    SAY("the seventh: %s", end_of(seventh));
    CALL(tcsetpgrp(tty, own));
    signal(SIGTTOU, SIG_DFL);
    signal(SIGINT, SIG_DFL);
}

/* One that gets the terminal as 0, 1 and 2, from one number. */
static void handed_over(void)
{
    posix_spawn_file_actions_t actions;
    pid_t child;

    MUST(posix_spawn_file_actions_init(&actions) == 0);
    for (int i = 0; i < 3; i++)
        MUST(posix_spawn_file_actions_adddup2(&actions, tty, i) == 0);
    MUST(posix_spawn(&child, CHILD, &actions, NULL, (char *[]){ "child", "talk", NULL }, environ) == 0);
    posix_spawn_file_actions_destroy(&actions);
    SAY("a child that has it as 0, 1 and 2: %s", end_of(child));
}

static int compare(void)
{
    compare_begin();
    children_begin();
    tty = open("/dev/tty", O_RDWR | O_CLOEXEC);
    MUST(tty >= 0);
#ifndef ON_LINUX
    MUST(tcgetpgrp(tty) == INT_MAX); /* nobody, until somebody writes the list */
    MUST(tcsetpgrp(tty, getpgrp()) == 0);
#endif
    MUST(tcgetattr(tty, &at_start) == 0);
    which();
    own_terminal();
    attributes();
    lines();
    keys();
    limits();
    sizes();
    waits();
    interrupt();
    groups();
    handed_over();
    MUST(close(tty) == 0 && unlink("file") == 0);
    children_end();
    return compare_end();
}

/* ---- The children ---- */

static int child(int count, char **args)
{
    const char *word = args[1];
    char line[20];

    if (strcmp(word, "wait") == 0) {
        MUST(write(1, "w", 1) == 1);
        for (;;)
            sleep(100);
    }
    if (strcmp(word, "talk") == 0) {
        if (!isatty(0) || !isatty(1) || !isatty(2))
            return 1;
        type_in(1, "talk\r");
        if (read(0, line, sizeof line) != 5 || memcmp(line, "talk\n", 5) != 0)
            return 2;
        type_in(2, "again\r");
        return read(0, line, sizeof line) == 6 ? 0 : 3;
    }
    return child_acts(count, args);
}

/* ---- What only we have ---- */

#ifndef ON_LINUX

static bool setting(const char *key)
{
    Database *settings;
    bool value;

    MUST(res2h_db_open("/shared/pty1/settings", OPEN_READ, &settings, NULL, 0) == OK);
    MUST(res2h_db_get_bool(settings, key, &value) == OK);
    res2h_db_close(settings);
    return value;
}

static void change_setting(const char *key, bool value)
{
    Database *settings;

    MUST(res2h_db_open("/shared/pty1/settings", OPEN_WRITE, &settings, NULL, 0) == OK);
    MUST(res2h_db_set_bool(settings, key, value) == OK && res2h_db_close(settings) == OK);
}

/* The pty's own settings, also changed by another program. */
static void pty_settings(void)
{
    struct termios t;

    MUST(setting("lines") && setting("echo") && !setting("ctrl_c_as_key") && setting("newlines"));
    MUST(tcgetattr(tty, &t) == 0);
    at_start = t;
    cfmakeraw(&t);
    MUST(tcsetattr(tty, TCSANOW, &t) == 0);
    MUST(!setting("lines") && !setting("echo") && setting("ctrl_c_as_key") && !setting("newlines"));
    change_setting("newlines", true);
    change_setting("echo", true);
    MUST(tcgetattr(tty, &t) == 0 && t.c_oflag == (OPOST | ONLCR) && t.c_lflag & ECHO && !(t.c_lflag & ICANON));
    change_setting("newlines", false);
    MUST(tcgetattr(tty, &t) == 0 && t.c_oflag == ONLCR);

    /* VMIN over 1 counts as 1. */
    set_keys(3, 0);
    type("a");
    MUST(strcmp(read_text(20), "1: 61") == 0);

    /* VMIN does nothing once another program wants lines. */
    set_keys(0, 0);
    change_setting("lines", true);
    type("b\r");
    MUST(strcmp(read_text(20), "2: 62 0a") == 0);
    put_back();
}

static void names(void)
{
    char *const terminal = strdup(getenv("TERMINAL"));
    const int out = open("/dev/tty", O_WRONLY);
    int count;

    MUST(strcmp(ttyname(tty), "/shared/pty1/input") == 0 && strcmp(ttyname(out), "/shared/pty1/output") == 0);
    MUST(close(out) == 0);
    MUST(ioctl(tty, FIONREAD, &count) == -1 && errno == EINVAL);
    MUST(ioctl(tty, TIOCSWINSZ, &(struct winsize){ 0 }) == -1 && errno == EINVAL);
    MUST(unsetenv("TERMINAL") == 0);
    MUST(open("/dev/tty", O_RDWR) == -1 && errno == ENXIO && !fopen("/dev/tty", "r") && errno == ENXIO);
    MUST(isatty(tty) == 1);
    MUST(setenv("TERMINAL", "/shared/none", 1) == 0);
    MUST(open("/dev/tty", O_RDWR) == -1 && errno == ENXIO);
    MUST(setenv("TERMINAL", terminal, 1) == 0);
    free(terminal);
}

/* A child of vfork can't put itself in front, as it has no number yet; its parent can. */
static void from_child_lines(void)
{
    volatile int result = 5, error = 0;
    const pid_t started = vfork();

    if (started == 0) {
        setpgid(0, 0);
        result = tcsetpgrp(tty, getpid());
        error = errno;
        _exit(3);
    }
    MUST(started > 0 && result == -1 && error == EPERM && strcmp(end_of(started), "result 3") == 0);
}

/* More than the list of the terminal holds: 16 are in it, and the others only in the log. */
static void many(void)
{
    pid_t each[18];

    for (int i = 0; i < 18; i++)
        each[i] = start_in(i ? each[0] : 0, "wait");
    MUST(tcsetpgrp(tty, each[0]) == 0 && tcgetpgrp(tty) == each[0]);
    type("\3");
    for (int i = 0; i < 16; i++)
        MUST(strcmp(end_of(each[i]), "signal 2") == 0);
    for (int i = 16; i < 18; i++) {
        MUST(waitpid(each[i], NULL, WNOHANG) == 0 && kill(each[i], SIGKILL) == 0);
        end_of(each[i]);
    }
    MUST(tcsetpgrp(tty, getpgrp()) == 0);
}

static int ours(void)
{
    MUST(symlink(ITSELF, "/tmp/child") == 0 && chdir("/tmp") == 0 && chmod(ITSELF, 0755) == 0);
    tty = open("/dev/tty", O_RDWR | O_CLOEXEC);
    MUST(tty >= 0);
    pty_settings();
    names();
    from_child_lines();
    many();
    MUST(unlink("/tmp/child") == 0);
    return 0;
}

/* For test/user/posix.py: asks for one key, as many programs do. */
static int ask_key(void)
{
    struct termios before, t;
    char key;

    if (tcgetattr(0, &before) < 0)
        return 2;
    t = before;
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    if (tcsetattr(0, TCSAFLUSH, &t) < 0)
        return 3;
    printf("which key? ");
    fflush(stdout);

    const ssize_t got = read(0, &key, 1);

    tcsetattr(0, TCSANOW, &before);
    printf("%s\n", got < 0 ? error_name() : (char[]){ '<', key, '>', '\0' });
    return 0;
}

/* For test/user/posix.py: says the size at the start and at each new one, until a key. */
static int follow_size(void)
{
    struct pollfd one = { .fd = 0, .events = POLLIN };
    struct termios before, t;
    int said_sizes = -1;

    tty = 0;
    signal(SIGWINCH, count_size);
    if (tcgetattr(0, &before) < 0)
        return 2;
    t = before;
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    if (tcsetattr(0, TCSAFLUSH, &t) < 0)
        return 3;
    do {
        while (said_sizes != new_sizes) {
            said_sizes = new_sizes;
            printf("size %s\n", size_text());
            fflush(stdout);
        }
    } while (poll(&one, 1, -1) < 0 && errno == EINTR);
    tcsetattr(0, TCSAFLUSH, &before);
    printf("bye\n");
    return 0;
}

static int64_t time_reads(int count)
{
    const int64_t begin = now_ms();

    for (int i = 0; i < count; i++)
        read_text(20);
    return now_ms() - begin;
}

/* What the calls that programs make often cost. */
static int times(void)
{
    char text[200];
    struct termios t;
    int64_t begin, each[4];

    tty = open("/dev/tty", O_RDWR);
    MUST(tty >= 0 && tcgetattr(tty, &at_start) == 0);
    begin = now_ms();
    for (int i = 0; i < 1000; i++)
        isatty(tty);
    each[0] = now_ms() - begin;
    begin = now_ms();
    for (int i = 0; i < 100; i++)
        tcgetattr(tty, &t);
    each[1] = now_ms() - begin;
    set_keys(1, 0);
    MUST(fcntl(tty, F_SETFL, O_NONBLOCK) == 0);
    each[2] = time_reads(100);
    set_keys(0, 0);
    each[3] = time_reads(100);
    put_back();
    snprintf(text, sizeof text, "us each: isatty %d, tcgetattr %d, a read of nothing %d, with VMIN 0 %d", (int)each[0],
             (int)each[1] * 10, (int)each[2] * 10, (int)each[3] * 10);
    b2h_log(text);
    return 0;
}

#endif

int main(int argument_count, char **args)
{
    if (argument_count > 1 && strcmp(args[0], "child") == 0)
        return child(argument_count, args);
#ifndef ON_LINUX
    if (argument_count > 1 && args[1][0])
        switch (args[1][0]) {
        case 'o': return ours();
        case 'k': return ask_key();
        case 'w': return follow_size();
        case 's': return system(args[2]); /* for test/user/sh.py */
        default: return times();
        }
#endif
    return compare();
}
