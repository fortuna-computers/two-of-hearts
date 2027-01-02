/* poll, select and alarm in posix.1, compared with Linux (posix-compare.h). Without arguments: all that is compared. With
 * a letter: what only we have. test/kernel/posix-waits.c starts it, from /tmp. */
#ifndef ON_LINUX
#include "posix-waits-linux.h"
#define ITSELF "/tmp/posix-waits.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#include <poll.h>
#include <stdint.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>

static int64_t now_us(void)
{
    struct timespec now;

    MUST(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return now.tv_sec * INT64_C(1000000) + now.tv_nsec / 1000;
}

/* Whether what began then took so long, and not much more: the computer may be busy. */
static bool took(int64_t begin, int ms)
{
    const int64_t passed = (now_us() - begin) / 1000;

    return passed >= ms && passed < ms + 450;
}

/* ---- What is waited for ---- */

static int empty[2], with_text[2], full[2], ended[2], unread[2];

static void fill(int writer)
{
    char piece[4096] = { 0 };

    MUST(fcntl(writer, F_SETFL, O_NONBLOCK) == 0);
    while (write(writer, piece, sizeof piece) > 0)
        ;
    MUST(errno == EAGAIN && fcntl(writer, F_SETFL, 0) == 0);
}

static void close_both(const int ends[2])
{
    MUST(close(ends[0]) == 0 && close(ends[1]) == 0);
}

static void make_pipes(void)
{
    MUST(pipe(empty) == 0 && pipe(with_text) == 0 && pipe(full) == 0 && pipe(ended) == 0 && pipe(unread) == 0);
    MUST(write(with_text[1], "abc", 3) == 3 && close(ended[1]) == 0 && close(unread[0]) == 0);
    fill(full[1]);
}

static void close_pipes(void)
{
    close_both(empty);
    close_both(with_text);
    close_both(full);
    MUST(close(ended[0]) == 0 && close(unread[1]) == 0);
}

/* ---- poll ---- */

static const char *bits_text(int bits)
{
    static char text[80];

    snprintf(text, sizeof text, "%s%s%s%s%s%s%s", bits & POLLIN ? " in" : "", bits & POLLOUT ? " out" : "",
             bits & POLLRDNORM ? " rdnorm" : "", bits & POLLWRNORM ? " wrnorm" : "", bits & POLLERR ? " err" : "",
             bits & POLLHUP ? " hup" : "", bits & POLLNVAL ? " nval" : "");
    return text;
}

/* One number, without waiting: "1: in out". */
static const char *poll_one(int number, int events)
{
    static char text[100];
    struct pollfd one = { .fd = number, .events = (short)events, .revents = 77 };

    errno = 0;

    const int result = poll(&one, 1, 0);

    snprintf(text, sizeof text, "%s:%s", result_text(result), bits_text(one.revents));
    return text;
}

#define BOTH (POLLIN | POLLOUT)
#define POLL_ONE(number, events) SAY("%s, %s: %s", #number, #events, poll_one(number, events))
#define POLL_ONE_OURS(ours, number, events) \
    SAY_OURS(#number ", " #events ": " ours, "%s, %s: %s", #number, #events, poll_one(number, events))

static void each_kind(void)
{
    const int file = open("file", O_RDWR | O_CREAT, 0644), reads = open("file", O_RDONLY), folder = open(".", O_RDONLY),
              null = open("/dev/null", O_RDWR);

    MUST(file >= 0 && reads >= 0 && folder >= 0 && null >= 0);
    POLL_ONE(empty[0], POLLIN);
    POLL_ONE(empty[0], BOTH);
    POLL_ONE(empty[0], 0);
    POLL_ONE(empty[1], POLLOUT);
    POLL_ONE(empty[1], BOTH);
    POLL_ONE(empty[1], POLLIN);
    POLL_ONE(with_text[0], POLLIN);
    POLL_ONE(with_text[0], POLLIN | POLLRDNORM);
    POLL_ONE(with_text[0], POLLRDNORM);
    POLL_ONE(with_text[0], POLLOUT);
    POLL_ONE(with_text[0], POLLPRI);
    POLL_ONE(with_text[0], 0);
    POLL_ONE(with_text[1], POLLOUT | POLLWRNORM);
    POLL_ONE(full[0], BOTH);
    POLL_ONE(full[1], POLLOUT);
    /* The kernel says only that a read or a write wouldn't wait. */
    POLL_ONE_OURS("1: in", ended[0], POLLIN);
    POLL_ONE_OURS("0:", ended[0], 0);
    POLL_ONE_OURS("1: out", unread[1], POLLOUT);
    POLL_ONE(file, BOTH);
    POLL_ONE(file, POLLIN);
    POLL_ONE(file, 0);
    POLL_ONE(file, POLLPRI);
    POLL_ONE(reads, BOTH);
    POLL_ONE(folder, BOTH);
    POLL_ONE(null, BOTH);
    POLL_ONE(0, POLLIN);
    POLL_ONE(1, POLLOUT);
    POLL_ONE(99, POLLIN);
    POLL_ONE(99, 0);
    POLL_ONE(2000, POLLIN);
    POLL_ONE(-1, BOTH);
    POLL_ONE(-7, 0);
    SAY("and then it is the end: %d", (int)read(ended[0], &(char){ 0 }, 1));
    MUST(close(file) == 0 && close(reads) == 0 && close(folder) == 0 && close(null) == 0 && unlink("file") == 0);
}

static void several(void)
{
    struct pollfd all[] = { { empty[0], POLLIN, 1 }, { with_text[0], POLLIN, 0 }, { -1, POLLIN, 9 },
                            { with_text[0], BOTH, 0 }, { full[1], POLLOUT, 9 }, { 99, POLLIN, 0 }, { empty[1], POLLOUT, 0 } };
    const int count = sizeof all / sizeof all[0];

    CALL(poll(all, (nfds_t)count, -1));
    for (int i = 0; i < count; i++)
        SAY("%d:%s", i, bits_text(all[i].revents));
    SAY("read: %d", (int)read(with_text[0], &(char){ 0 }, 1));
    CALL(poll(all, (nfds_t)count, 1000));
    CALL(poll(NULL, 0, 0));
}

static void poll_times(void)
{
    struct pollfd all[] = { { empty[0], POLLIN, 0 }, { full[1], POLLOUT, 0 } };
    int64_t begin = now_us();

    CALL(poll(all, 2, 0));
    SAY("at once: %d", took(begin, 0));
    begin = now_us();
    CALL(poll(all, 2, 50));
    SAY("50 ms: %d", took(begin, 50));
    begin = now_us();
    CALL(poll(NULL, 0, 50));
    SAY("50 ms, of nothing: %d", took(begin, 50));
    all[0].fd = -1;
    begin = now_us();
    CALL(poll(all, 1, 50));
    SAY("50 ms, of a number under 0: %d", took(begin, 50));
    all[0].fd = empty[0];

    begin = now_us();
    CALL(ppoll(all, 2, &(struct timespec){ 0, 50000000 }, NULL));
    SAY("ppoll, 50 ms: %d", took(begin, 50));
    begin = now_us();
    CALL(ppoll(all, 2, &(struct timespec){ 0, 120000000 }, &(sigset_t){ 0 }));
    SAY("ppoll with a mask, 120 ms: %d", took(begin, 120));
    CALL(ppoll(all, 2, &(struct timespec){ 0, 0 }, &(sigset_t){ 0 }));
    CALL(ppoll(all, 2, &(struct timespec){ -1, 0 }, NULL));
    CALL(ppoll(all, 2, &(struct timespec){ 0, 1000000000 }, NULL));
    all[0].fd = with_text[0];
    CALL(ppoll(all, 2, NULL, NULL));
    CALL(ppoll(all, 2, NULL, &(sigset_t){ 0 }));
    CALL(ppoll(all, 2, &(struct timespec){ INT64_MAX, 0 }, NULL));
    SAY("the first:%s", bits_text(all[0].revents));
}

/* So many pipes, of which the last has something. */
static void many(int count)
{
    struct pollfd all[65];
    int ends[65][2];

    for (int i = 0; i < count; i++) {
        MUST(pipe(ends[i]) == 0);
        all[i] = (struct pollfd){ .fd = ends[i][0], .events = POLLIN };
    }

    const int nothing = poll(all, (nfds_t)count, 0), error = errno;

    MUST(write(ends[count - 1][1], "x", 1) == 1);

    const int one = poll(all, (nfds_t)count, 1000);

    if (count <= 64) {
        SAY("%d pipes: %d, and then %d:%s", count, nothing, one, bits_text(all[count - 1].revents));
    } else {
#ifndef ON_LINUX
        MUST(nothing == -1 && error == EINVAL && one == -1);
#endif
        SAY_OURS("65 pipes: -1", "65 pipes: %d", nothing);
    }
    (void)error;
    for (int i = 0; i < count; i++)
        close_both(ends[i]);
}

/* ---- select ---- */

static fd_set set_of(int first, int second)
{
    fd_set set;

    FD_ZERO(&set);
    if (first >= 0)
        FD_SET(first, &set);
    if (second >= 0)
        FD_SET(second, &set);
    return set;
}

static void say_sets(const char *what, int result, const fd_set *read, const fd_set *write, const fd_set *other)
{
    char text[160];
    int at = snprintf(text, sizeof text, "%s: %s, read", what, result_text(result));

    for (int i = 0; i < 40; i++)
        if (FD_ISSET(i, read))
            at += snprintf(text + at, sizeof text - (size_t)at, " %d", i);
    at += snprintf(text + at, sizeof text - (size_t)at, ", write");
    for (int i = 0; i < 40; i++)
        if (FD_ISSET(i, write))
            at += snprintf(text + at, sizeof text - (size_t)at, " %d", i);
    at += snprintf(text + at, sizeof text - (size_t)at, ", other");
    for (int i = 0; i < 40; i++)
        if (FD_ISSET(i, other))
            at += snprintf(text + at, sizeof text - (size_t)at, " %d", i);
    SAY("%s", text);
}

static void try_select(const char *what, int end, fd_set read, fd_set write, fd_set other, int ms)
{
    struct timeval limit = { ms / 1000, ms % 1000 * 1000 };

    errno = 0;

    const int result = select(end, &read, &write, &other, ms < 0 ? NULL : &limit);

    say_sets(what, result, &read, &write, &other);
}

static void selects(void)
{
    const fd_set none = set_of(-1, -1);
    const int file = open("file", O_RDWR | O_CREAT, 0644);
    fd_set set;
    struct timeval limit = { 0, 50000 };
    int64_t begin;

    MUST(file >= 0);
    try_select("nothing ready", 40, set_of(empty[0], -1), set_of(full[1], -1), none, 0);
    try_select("something to read", 40, set_of(empty[0], with_text[0]), set_of(full[1], -1), none, -1);
    try_select("room", 40, set_of(empty[0], -1), set_of(empty[1], full[1]), none, 1000);
    try_select("both", 40, set_of(with_text[0], empty[0]), set_of(empty[1], with_text[1]), none, 1000);
    try_select("the same number", 40, set_of(file, -1), set_of(file, -1), set_of(file, -1), 1000);
    try_select("the end", 40, set_of(ended[0], -1), none, none, 1000);
    try_select("nobody reads", 40, none, set_of(unread[1], -1), none, 1000);
    try_select("other", 40, none, none, set_of(with_text[0], -1), 0);
    try_select("past the end of the sets", with_text[0], set_of(with_text[0], -1), none, none, 0);
    try_select("not open", 40, set_of(39, with_text[0]), none, none, 1000);
    try_select("not open, in other", 40, none, none, set_of(39, -1), 1000);
    try_select("a wrong count", -1, set_of(with_text[0], -1), none, none, 0);
    set = set_of(with_text[0], -1);
    CALL(select(FD_SETSIZE, &set, NULL, NULL, NULL));
    CALL(select(FD_SETSIZE + 1000, &set, NULL, NULL, NULL));
    CALL(select(0, NULL, NULL, NULL, &(struct timeval){ -1, 0 }));
    CALL(select(0, NULL, NULL, NULL, &(struct timeval){ 0, -1 }));
    begin = now_us();
    CALL(select(0, NULL, NULL, NULL, &limit));
    SAY("50 ms, of nothing: %d", took(begin, 50));
    SAY_OURS("the time that is left: as it was", "the time that is left: %s", limit.tv_usec == 50000 ? "as it was" : "0");
    set = set_of(empty[0], -1);
    begin = now_us();
    CALL(pselect(40, &set, NULL, NULL, &(struct timespec){ 0, 50000000 }, NULL));
    SAY("pselect, 50 ms: %d %d", took(begin, 50), FD_ISSET(empty[0], &set));
    set = set_of(with_text[0], -1);
    CALL(pselect(40, &set, NULL, NULL, NULL, &(sigset_t){ 0 }));
    CALL(pselect(40, &set, NULL, NULL, &(struct timespec){ 0, 1000000000 }, NULL));
    MUST(close(file) == 0 && unlink("file") == 0);
}

/* ---- What comes meanwhile ---- */

static volatile sig_atomic_t runs, last;

static void note(int number)
{
    last = number;
    runs = runs + 1;
}

static void set_function(int number, void (*function)(int), int flags)
{
    struct sigaction action = { .sa_handler = function, .sa_flags = flags };

    sigemptyset(&action.sa_mask);
    MUST(sigaction(number, &action, NULL) == 0);
    runs = 0;
}

static sigset_t set_with(int number)
{
    sigset_t set;

    MUST(sigemptyset(&set) == 0 && (!number || sigaddset(&set, number) == 0));
    return set;
}

/* A child that says "w", and after 150 ms does what the word says: with this signal, or this number of bytes. */
static pid_t start(const char *word, int number, int output)
{
    char text[12];
    char *const args[] = { "child", (char *)word, text, NULL };
    posix_spawn_file_actions_t actions;
    pid_t started;
    int ready[2];
    char byte;

    snprintf(text, sizeof text, "%d", number);
    MUST(pipe2(ready, O_CLOEXEC) == 0 && posix_spawn_file_actions_init(&actions) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, ready[1], 2) == 0);
    MUST(output < 0 || posix_spawn_file_actions_adddup2(&actions, output, 1) == 0);
    MUST(posix_spawn(&started, CHILD, &actions, NULL, args, environ) == 0);
    posix_spawn_file_actions_destroy(&actions);
    MUST(close(ready[1]) == 0 && read(ready[0], &byte, 1) == 1 && close(ready[0]) == 0);
    return started;
}

static const char *end_after_all(pid_t started)
{
    int status;
    pid_t found;

    while ((found = waitpid(started, &status, 0)) < 0 && errno == EINTR)
        ;
    return found == started ? status_text(status) : error_name();
}

static void meanwhile(void)
{
    struct pollfd one = { .fd = empty[0], .events = POLLIN };
    fd_set set = set_of(empty[0], -1);
    sigset_t blocked = set_with(SIGUSR1), none = set_with(0), now;
    int64_t begin;
    char byte;
    pid_t child;

    child = start("write", 1, empty[1]);
    CALL(poll(&one, 1, -1));
    SAY("a child writes:%s %d", bits_text(one.revents), (int)read(empty[0], &byte, 1));
    SAY("its end: %s", end_of(child));
    child = start("write", 1, empty[1]);
    CALL(select(40, &set, NULL, NULL, NULL));
    SAY("select: %d %d", FD_ISSET(empty[0], &set), (int)read(empty[0], &byte, 1));
    SAY("its end: %s", end_of(child));

    /* SA_RESTART changes nothing here. */
    set_function(SIGUSR1, note, SA_RESTART);
    child = start("kill", SIGUSR1, -1);
    CALL(poll(&one, 1, -1));
    SAY("a function: %d", (int)runs);
    SAY("its end: %s", end_after_all(child));
    child = start("kill", SIGUSR1, -1);
    CALL(select(40, &set, NULL, NULL, NULL));
    SAY("a function: %d", (int)runs);
    SAY("its end: %s", end_after_all(child));

    /* One that is ignored. */
    set_function(SIGUSR1, SIG_IGN, 0);
    child = start("kill", SIGUSR1, -1);
    begin = now_us();
    CALL(poll(&one, 1, 300));
    SAY("ignored: %d", took(begin, 300));
    SAY("its end: %s", end_after_all(child));

    /* One that is blocked, and let through only in the wait. */
    set_function(SIGUSR1, note, 0);
    CALL(sigprocmask(SIG_BLOCK, &blocked, NULL));
    child = start("kill", SIGUSR1, -1);
    CALL(poll(&one, 1, 300));
    SAY("blocked: %d", (int)runs);
    CALL(ppoll(&one, 1, NULL, &none));
    SAY("let through: %d", (int)runs);
    SAY("its end: %s", end_after_all(child));
    child = start("kill", SIGUSR1, -1);
    CALL(ppoll(&one, 1, NULL, &none));
    SAY("while it waits: %d", (int)runs);
    SAY("its end: %s", end_after_all(child));
    child = start("kill", SIGUSR1, -1);
    CALL(pselect(40, &set, NULL, NULL, NULL, &none));
    SAY("pselect: %d", (int)runs);
    SAY("its end: %s", end_after_all(child));
    MUST(sigprocmask(SIG_BLOCK, NULL, &now) == 0);
    SAY("still blocked: %d", sigismember(&now, SIGUSR1));
    CALL(sigprocmask(SIG_UNBLOCK, &blocked, NULL));
    signal(SIGUSR1, SIG_DFL);
}

/* ---- alarm ---- */

static const char *timer_text(const struct itimerval *t)
{
    static char text[80];

    snprintf(text, sizeof text, "%s, each %ld.%06ld", t->it_value.tv_sec || t->it_value.tv_usec ? "set" : "not set",
             (long)t->it_interval.tv_sec, (long)t->it_interval.tv_usec);
    return text;
}

static struct itimerval every(int first_ms, int each_ms)
{
    return (struct itimerval){ .it_value = { first_ms / 1000, first_ms % 1000 * 1000 },
                               .it_interval = { each_ms / 1000, each_ms % 1000 * 1000 } };
}

static void alarms(void)
{
    struct pollfd one = { .fd = empty[0], .events = POLLIN };
    struct itimerval timer, before;
    int64_t begin;
    char byte;

    set_function(SIGALRM, note, 0);
    CALL(alarm(0));
    CALL(alarm(1));
    begin = now_us();
    CALL(pause());
    SAY("alarm ends pause: %d %d", last == SIGALRM, took(begin, 950));
    CALL(alarm(0));

    timer = every(100, 0);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    CALL(read(empty[0], &byte, 1));
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    begin = now_us();
    CALL(poll(&one, 1, 5000));
    SAY("it ends poll: %d", took(begin, 90));
    CALL(getitimer(ITIMER_REAL, &before));
    SAY("once: %s", timer_text(&before));
    set_function(SIGALRM, note, SA_RESTART);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    CALL(poll(&one, 1, 5000));

    /* Set again before its time, and stopped. */
    runs = 0;
    CALL(alarm(100));
    CALL(alarm(50));
    timer = every(10400, 0);
    CALL(setitimer(ITIMER_REAL, &timer, &before));
    SAY("before: %s, %d", timer_text(&before), before.it_value.tv_sec == 49);
    CALL(alarm(7));
    timer = every(300, 0);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    CALL(alarm(7)); /* under half a second is 1, not 0 */
    timer = every(100, 0);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    timer = every(0, 20);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    CALL(poll(NULL, 0, 200));
    SAY("stopped: %d", (int)runs);
    CALL(getitimer(ITIMER_REAL, &before));
    SAY("stopped: %s", timer_text(&before));

    /* Ten times, while the program calculates. */
    runs = 0;
    timer = every(20, 20);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    begin = now_us();
    while (runs < 10)
        MUST(now_us() - begin < 10000000);
    SAY("10 times, each 20 ms: %d", took(begin, 180));
    CALL(getitimer(ITIMER_REAL, &before));
    SAY("it goes on: %s", timer_text(&before));
    timer = every(0, 0);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));

    CALL(ualarm(900000, 0));
    SAY("ualarm: %d", ualarm(50000, 50000) > 500000);
    runs = 0;
    while (runs < 3)
        pause();
    SAY("ualarm: %d", ualarm(0, 0) <= 50000);

    timer.it_value.tv_usec = 1000000;
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    timer.it_value.tv_usec = -1;
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    timer = every(0, 0);
    CALL(setitimer(9, &timer, NULL));
    CALL(getitimer(9, &timer));
    CALL_OURS("-1 EINVAL", setitimer(ITIMER_VIRTUAL, &timer, NULL)); /* the kernel doesn't count them so finely */
    CALL_OURS("-1 EINVAL", getitimer(ITIMER_PROF, &timer));

    /* Blocked and ignored, as the others. */
    sigset_t blocked = set_with(SIGALRM);
    int number = 0;

    CALL(sigprocmask(SIG_BLOCK, &blocked, NULL));
    timer = every(50, 0);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    CALL(sigwait(&blocked, &number));
    SAY("sigwait: %d", number == SIGALRM);
    CALL(sigprocmask(SIG_UNBLOCK, &blocked, NULL));
    signal(SIGALRM, SIG_IGN);
    CALL(setitimer(ITIMER_REAL, &timer, NULL));
    CALL(poll(NULL, 0, 150));
    signal(SIGALRM, SIG_DFL);

    /* Without a function it ends the program, which the parent sees as for any other signal that it didn't send. */
    SAY_OURS("without a function: signal 15", "without a function: %s", end_of(start("alarm", 0, -1)));
}

/* ---- The children ---- */

static int child(int argument_count, char **args)
{
    const char *word = args[1];
    const int number = argument_count > 2 ? atoi(args[2]) : 0;
    const struct itimerval soon = every(50, 0);

    MUST(write(2, "w", 1) == 1);
    usleep(150000);
    if (strcmp(word, "write") == 0)
        return write(1, "xyz", (size_t)number) == number ? 0 : 1;
    if (strcmp(word, "kill") == 0)
        return kill(getppid(), number) == 0 ? 0 : 1;
    if (strcmp(word, "alarm") == 0) {
        setitimer(ITIMER_REAL, &soon, NULL);
        for (;;)
            sleep(100);
    }
    return child_acts(argument_count, args);
}

static int compare(void)
{
    compare_begin();
    children_begin();
    make_pipes();
    each_kind();
    several();
    poll_times();
    many(64);
    many(65);
    selects();
    close_pipes();
    make_pipes();
    meanwhile();
    alarms();
    close_pipes();
    children_end();
    return compare_end();
}

/* ---- What only we have ---- */

#ifndef ON_LINUX

/* More numbers than there can be. */
static void too_many(void)
{
    struct pollfd *const all = calloc(1025, sizeof *all);

    MUST(all);
    for (int i = 0; i < 1025; i++)
        all[i].fd = -1;
    MUST(poll(all, 1024, 0) == 0 && poll(all, 1025, 0) == -1 && errno == EINVAL);
    free(all);
}

/* In the lines of vfork's child an alarm is nobody's, and this program's stays. */
static void from_child_lines(void)
{
    const struct itimerval soon = every(50, 0);
    volatile int result = 5, error = 0, left = 5;

    MUST(alarm(100) == 0);

    const pid_t started = vfork();

    if (started == 0) {
        left = (int)alarm(0) + (int)alarm(3);
        result = setitimer(ITIMER_REAL, &soon, NULL);
        error = errno;
        _exit(3);
    }
    MUST(started > 0 && left == 0 && result == -1 && error == EINVAL && strcmp(end_of(started), "result 3") == 0);
    MUST(alarm(0) == 100);
}

static void report(const char *what, int64_t begin, int count)
{
    char text[100];

    snprintf(text, sizeof text, "%s: %d us", what, (int)((now_us() - begin) / count));
    b2h_log(text);
}

static int times(void)
{
    enum { COUNT = 1000 };
    int ends[2];

    MUST(pipe(ends) == 0 && write(ends[1], "x", 1) == 1);

    struct pollfd one = { .fd = ends[0], .events = POLLIN };
    fd_set set = set_of(ends[0], -1);
    int64_t begin = now_us();

    for (int i = 0; i < COUNT; i++)
        MUST(poll(&one, 1, -1) == 1);
    report("poll of a pipe that is ready, without a limit", begin, COUNT);
    begin = now_us();
    for (int i = 0; i < COUNT; i++)
        MUST(poll(&one, 1, 1000) == 1);
    report("with a limit", begin, COUNT);
    begin = now_us();
    for (int i = 0; i < COUNT; i++)
        MUST(select(ends[0] + 1, &set, NULL, NULL, NULL) == 1);
    report("select", begin, COUNT);
    begin = now_us();
    for (int i = 0; i < COUNT; i++)
        alarm(100);
    report("alarm", begin, COUNT);
    alarm(0);
    close_both(ends);
    return 0;
}

#endif

int main(int argument_count, char **args)
{
    if (argument_count > 1 && strcmp(args[0], "child") == 0)
        return child(argument_count, args);
#ifndef ON_LINUX
    if (argument_count > 1 && args[1][0] == 'o') {
        too_many();
        from_child_lines();
        return 0;
    }
    if (argument_count > 1 && args[1][0])
        return times();
#endif
    return compare();
}
