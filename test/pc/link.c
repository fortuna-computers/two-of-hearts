/* The emulator's link: the kernel's side, and its user in the same process. */
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>

#include "computer.h"
#include "link-user.h"
#include "log.h"
#include "pc.h"

#define CALM_MS 100 /* long enough to notice something that must not come */

static int user_connect(void)
{
    return connect_to(folder_path());
}

/* Reads exactly this much, or less at the end, or if nothing comes for long. */
static size_t receive(int fd, char *buf, size_t size)
{
    struct pollfd input = { .fd = fd, .events = POLLIN };
    size_t count = 0;

    while (count < size && poll(&input, 1, SOON_US / 1000) > 0) {
        ssize_t n = recv(fd, buf + count, size - count, 0);

        if (n <= 0)
            break;
        count += (size_t)n;
    }
    return count;
}

static bool receives(int fd, const char *wanted)
{
    char buf[256] = "";
    size_t size = strlen(wanted);

    return receive(fd, buf, size) == size && memcmp(buf, wanted, size) == 0;
}

static bool nothing_comes(int fd)
{
    return poll(&(struct pollfd){ .fd = fd, .events = POLLIN }, 1, CALM_MS) == 0;
}

/* True once the connection is closed, after what was still on the way. */
static bool is_closed(int fd)
{
    static char rest[65536];

    while (receive(fd, rest, sizeof rest) == sizeof rest)
        ;
    ssize_t n = recv(fd, rest, 1, MSG_DONTWAIT);
    return n == 0 || (n < 0 && errno == ECONNRESET);
}

/* ---- What goes to the standard output meanwhile, in a file ---- */

static int real_output;

static int start_capture(void)
{
    char path[] = "/tmp/link-test-XXXXXX";
    int file = mkostemp(path, O_CLOEXEC);

    CHECK(file >= 0);
    unlink(path);
    real_output = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 0);
    dup2(file, STDOUT_FILENO);
    return file;
}

static void end_capture(void)
{
    dup2(real_output, STDOUT_FILENO);
    close(real_output);
}

/* The lines of the log in this text, without their times. */
static void remove_times(char *lines)
{
    char *to = lines;

    for (char *line = lines; *line;) {
        char *text = strchr(line, ' ');
        char *end = strchr(line, '\n');

        CHECK(text && end && text < end);
        if (!text || !end)
            break;
        memmove(to, text + 1, (size_t)(end - text));
        to += end - text;
        line = end + 1;
    }
    *to = '\0';
}

/* ---- The tests ---- */

static void test_log(void)
{
    char shown[1024] = "", received[1024] = "";
    int file = start_capture();

    log_info("test", "nobody is there");
    int fd = user_connect();
    log_info("test", "first");
    log_error("test", "second");
    link_write("packet", 6); /* not for the terminal */
    log_info("test", "third");
    end_capture();

    CHECK(pread(file, shown, sizeof shown - 1, 0) > 0);
    char *with_user = strchr(shown, '\n') + 1;
    size_t size = strlen(with_user) + 6;
    CHECK(receive(fd, received, size) == size);
    char *packet = strstr(received, "packet");
    CHECK(packet != NULL);
    if (packet)
        memmove(packet, packet + 6, strlen(packet + 6) + 1);
    CHECK(strcmp(received, with_user) == 0); /* the times too */
    remove_times(shown);
    CHECK(strcmp(shown, "test: nobody is there\ntest: first\ntest: ERROR: second\n"
                        "test: third\n") == 0);
    CHECK(nothing_comes(fd));

    close(fd);
    close(file);
    CHECK(!link_has_user() || link_read(shown, 1) == 0);
    CHECK(!link_has_user());
}

static void test_reading(void)
{
    char buf[16] = "";

    CHECK(link_read(buf, sizeof buf) == 0); /* nobody */
    int fd = user_connect();
    CHECK(link_read(buf, sizeof buf) == 0);
    CHECK(link_has_user());

    CHECK(write(fd, "abc", 3) == 3);
    CHECK(link_read(buf, 0) == 0);
    CHECK(link_read(buf, 1) == 1 && buf[0] == 'a');
    CHECK(link_read(buf, 1) == 1 && buf[0] == 'b');
    CHECK(link_read(buf, sizeof buf) == 1 && buf[0] == 'c');
    CHECK(link_read(buf, sizeof buf) == 0);
    for (int i = 0; i < 5; i++)
        CHECK(write(fd, &"12345"[i], 1) == 1);
    CHECK(link_read(buf, sizeof buf) == 5 && memcmp(buf, "12345", 5) == 0);

    /* The console takes from it too, and what the user typed before leaving still counts. */
    CHECK(write(fd, "last", 4) == 4);
    close(fd);
    CHECK(console_read(buf, sizeof buf) == 4 && memcmp(buf, "last", 4) == 0);
    CHECK(link_has_user());
    CHECK(link_read(buf, sizeof buf) == 0);
    CHECK(!link_has_user());
}

static void test_next_user(void)
{
    char buf[16];
    int first = user_connect();

    link_write("one", 3);
    CHECK(receives(first, "one"));
    int second = user_connect(); /* waits */
    link_write("two", 3);
    CHECK(nothing_comes(second));
    CHECK(write(first, "old", 3) == 3 && write(second, "new", 3) == 3);
    close(first);

    /* For the first, who is gone. What they sent still counts, a goodbye for instance. */
    link_write("lost", 4);
    console_write("lost\n", 5);
    CHECK(nothing_comes(second));
    CHECK(link_read(buf, sizeof buf) == 3 && memcmp(buf, "old", 3) == 0);
    CHECK(link_read(buf, sizeof buf) == 0); /* the end */
    CHECK(link_read(buf, sizeof buf) == 3 && memcmp(buf, "new", 3) == 0);
    link_write("three", 5);
    CHECK(receives(second, "three"));

    /* A line of the log isn't for the one who has left, but for whoever is there. */
    int third = user_connect();
    close(second);
    console_write("line\n", 5);
    CHECK(receives(third, "line\n"));
    close(third);
    CHECK(link_read(buf, sizeof buf) == 0);
    CHECK(!link_has_user());
}

#define MANY (2 * 1024 * 1024) /* more than the socket holds */

static void *receive_many(void *arg)
{
    static char received[MANY];
    bool right = receive(*(int *)arg, received, MANY) == MANY;

    for (size_t i = 0; i < MANY && right; i++)
        right = received[i] == (char)(i % 251);
    return right ? arg : NULL;
}

static void test_large_write(void)
{
    static char sent[MANY];
    pthread_t user;
    void *right;
    int fd = user_connect();

    for (size_t i = 0; i < MANY; i++)
        sent[i] = (char)(i % 251);
    CHECK(pthread_create(&user, NULL, receive_many, &fd) == 0);
    link_write(sent, MANY);
    pthread_join(user, &right);
    CHECK(right != NULL);
    close(fd);
    CHECK(link_read(sent, 1) == 0);
}

static void test_user_who_does_not_read(void)
{
    char line[LOG_LINE_MAX - 40];
    int file = start_capture();
    int fd = user_connect();
    uint64_t start = time_now_us();

    memset(line, 'x', sizeof line - 1);
    line[sizeof line - 1] = '\0';
    for (size_t size = 0; size < 3 * 1024 * 1024; size += sizeof line)
        log_info("test", "%s", line);
    end_capture();
    close(file);
    CHECK(time_now_us() - start < SOON_US); /* it would be a second for each line */
    CHECK(!link_has_user());
    CHECK(is_closed(fd));
    close(fd);
}

/* ---- Users who come and go while threads write and read ---- */

static atomic_bool stopping;
static atomic_int running;

static void write_lines(void *arg)
{
    (void)arg;
    while (!atomic_load(&stopping)) {
        log_info("test", "0123456789");
        thread_sleep(1);
    }
    atomic_fetch_sub(&running, 1);
}

static void read_bytes(void *arg)
{
    char byte;

    (void)arg;
    while (!atomic_load(&stopping)) {
        while (link_read(&byte, 1) == 1)
            ;
        thread_sleep(1);
    }
    atomic_fetch_sub(&running, 1);
}

static void test_many_users(void)
{
    char byte;
    int file = start_capture();

    atomic_store(&running, 3);
    CHECK(thread_create("writer1", write_lines, NULL, 16384, PRIORITY_NORMAL));
    CHECK(thread_create("writer2", write_lines, NULL, 16384, PRIORITY_NORMAL));
    CHECK(thread_create("reader", read_bytes, NULL, 16384, PRIORITY_NORMAL));
    int bad = 0;
    for (int i = 0; i < 300; i++) {
        char start[64] = "";
        int fd = user_connect();
        size_t size = 0;
        unsigned seconds, ms;

        CHECK(write(fd, "k", 1) == 1);
        while (size < sizeof start - 1 && receive(fd, start + size, 1) == 1 && start[size] != '\n')
            size++;
        /* From the start of a line. */
        bad += sscanf(start, "%u.%3u test: 0123456789", &seconds, &ms) != 2 ||
               !strstr(start, " test: 0123456789\n");
        close(fd);
    }
    atomic_store(&stopping, true);
    WAIT_SOON(atomic_load(&running) == 0);
    end_capture();
    close(file);
    CHECK(bad == 0);
    CHECK(atomic_load(&running) == 0);
    while (link_has_user()) /* the last ones, who have left */
        link_read(&byte, 1);
}

/* ---- Another computer, whose folder has a long path and a file "link" left behind ---- */

static _Noreturn void run_echo(void)
{
    char byte;

    WAIT_SOON(link_read(&byte, 1) == 1);
    link_write(&byte, 1);
    exit(0);
}

static void test_long_path(void)
{
    char folder[512], path[600];
    size_t length = (size_t)snprintf(folder, sizeof folder, "%s/", getenv("HOME"));

    memset(folder + length, 'n', 200);
    folder[length + 200] = '\0';
    CHECK(mkdir(folder, 0700) == 0);
    setenv("HOME", folder, 1);
    strcat(folder, "/computer0"); /* what computer.h will use */
    CHECK(mkdir(folder, 0700) == 0);
    strcat(folder, "/.two-of-hearts");
    CHECK(mkdir(folder, 0700) == 0);
    snprintf(path, sizeof path, "%s/link", folder);
    int left = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    CHECK(left >= 0);
    close(left);

    computer_case = "echo";
    start_with_pipes();
    int fd = connect_to(folder);
    CHECK(write(fd, "e", 1) == 1);
    /* Its log comes too, if it was still starting. The echo is the last thing. */
    char answer[4096];
    size_t size = receive(fd, answer, sizeof answer);
    CHECK(size > 0 && size < sizeof answer && answer[size - 1] == 'e');
    CHECK(is_closed(fd));
    close(fd);
    int status = wait_end();
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    close_pipes();

    struct stat info;
    CHECK(stat(path, &info) == 0 && S_ISSOCK(info.st_mode) && (info.st_mode & 0777) == 0600);
}

void kernel_main(void)
{
    if (getenv("TEST_CASE"))
        run_echo();
    test_log();
    test_reading();
    test_next_user();
    test_large_write();
    test_user_who_does_not_read();
    test_many_users();
    test_long_path();
    test_end();
}
