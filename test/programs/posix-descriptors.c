/* The descriptors of posix.1, compared with Linux (posix-compare.h). Without arguments: all that is compared. With a
 * letter: what only we have, and what it starts. test/kernel/posix.c starts it, from /tmp. */
#ifndef ON_LINUX
#include "posix-descriptors-linux.h"
#define ITSELF "/tmp/posix-descriptors.prog"
#endif
#include "posix-compare.h"

#include <getopt.h>
#include <libgen.h>
#include <limits.h>
#include <sys/uio.h>

/* All that a file has, from another descriptor. */
static const char *content(const char *path)
{
    static char text[200];
    int file = open(path, O_RDONLY);
    ssize_t size = read(file, text, sizeof text - 1);

    MUST(file >= 0 && size >= 0 && close(file) == 0);
    text[size] = '\0';
    return text;
}

static int make_file(const char *path, const char *text)
{
    int file = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);

    MUST(file >= 0 && write(file, text, strlen(text)) == (ssize_t)strlen(text) && lseek(file, 0, SEEK_SET) == 0);
    return file;
}

/* ---- The numbers ---- */

static void numbers(void)
{
    static const int wrong[] = { -1, INT_MIN, 3, 800, INT_MAX };
    char byte = 0;
    struct iovec part = { &byte, 1 };

    CALL(open("/dev/null", O_RDWR));
    CALL(open("/dev/null", O_RDONLY));
    CALL(open("/dev/null", O_RDONLY));
    CALL(close(4));
    CALL(close(4));
    CALL(open("/dev/null", O_RDONLY));
    CALL(close(3));
    CALL(close(4));
    CALL(close(5));
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        int n = wrong[i];

        SAY("the number %d", n);
        CALL(read(n, &byte, 1));
        CALL(write(n, &byte, 1));
        CALL(lseek(n, 0, SEEK_SET));
        CALL(readv(n, &part, 1));
        CALL(writev(n, &part, 1));
        CALL(close(n));
        CALL(dup(n));
        CALL(dup2(n, 5));
        CALL(dup2(n, n));
        CALL(dup3(n, 5, 0));
        CALL(fcntl(n, F_GETFD));
        CALL(fcntl(n, F_SETFL, 0));
        CALL(fcntl(n, F_DUPFD, 0));
        CALL(ftruncate(n, 0));
        CALL(fsync(n));
        CALL(fdatasync(n));
    }

    /* Also 0, which was open from the start. */
    CALL(close(0));
    CALL(open("/dev/null", O_RDONLY));
}

/* ---- Opening ---- */

static void opening(void)
{
    char byte, long_name[300], long_path[5000];
    int file, folder;

    memset(long_name, 'a', sizeof long_name);
    long_name[sizeof long_name - 1] = '\0';
    for (size_t i = 0; i < sizeof long_path; i++)
        long_path[i] = i % 2 ? '/' : 'a';
    long_path[sizeof long_path - 1] = '\0';

    CALL(open("none", O_RDWR));
    CALL(open("", O_RDWR));
    CALL(open(long_name, O_RDWR));
    CALL(open(long_path, O_RDWR));
    CALL(open("none/file", O_RDWR | O_CREAT, 0644));
    CALL(file = open("file", O_WRONLY | O_CREAT | O_EXCL, 0644));
    CALL(open("file", O_WRONLY | O_CREAT | O_EXCL, 0644));
    CALL(write(file, "hello", 5));
    CALL(read(file, &byte, 1));
    CALL(read(file, &byte, 0));
    CALL(close(file));
    SAY("\"%s\"", content("file"));
    CALL(open("file/x", O_RDONLY));
    CALL(open("file/", O_RDONLY));

    CALL(file = open("file", O_RDONLY));
    CALL(write(file, "x", 1));
    CALL(write(file, "x", 0));
    CALL(close(file));
    CALL(file = open("file", O_WRONLY | O_TRUNC));
    SAY("\"%s\"", content("file"));
    CALL(write(file, "abc", 3));
    CALL(creat("file", 0644));
    SAY("\"%s\"", content("file"));
    CALL(close(file));
    CALL(close(file + 1));

    CALL(folder = open(".", O_RDONLY));
    CALL(read(folder, &byte, 1));
    CALL(write(folder, "x", 1));
    CALL(ftruncate(folder, 0));
    CALL(fsync(folder));
    CALL(dup(folder));
    CALL(close(folder));
    CALL(read(folder + 1, &byte, 1));
    CALL(close(folder + 1));
    CALL(open(".", O_RDWR));
    CALL(open(".", O_WRONLY));
    CALL(open(".", O_RDONLY | O_CREAT, 0644));
    CALL(folder = open("/tmp/", O_RDONLY | O_DIRECTORY));
    CALL(open("file", O_RDONLY | O_DIRECTORY));
    CALL(open("none", O_RDONLY | O_DIRECTORY));
    CALL(open("new/", O_WRONLY | O_CREAT, 0644));

    CALL(file = openat(AT_FDCWD, "file", O_RDONLY));
    CALL(close(file));
    CALL(file = openat(-5, "/dev/null", O_RDONLY));
    CALL(close(file));
    CALL(openat(700, "file", O_RDONLY));
    CALL(openat(folder, "none", O_RDONLY));
    MUST(close(folder) == 0);

    MUST(symlink("file", "link") == 0);
    CALL(open("link", O_RDONLY | O_NOFOLLOW));
    CALL(file = open("link", O_RDONLY));
    MUST(close(file) == 0 && remove("link") == 0);
    /* No write waits for the card, so it isn't promised. */
    CALL_OURS("-1 EINVAL", file = open("file", O_RDWR | O_SYNC));
    if (file >= 0)
        close(file);
    MUST(remove("file") == 0);
}

/* ---- Files ---- */

static void positions(void)
{
    char text[20] = "";
    int a = make_file("file", "abcdef"), b = open("file", O_RDWR), c;

    CALL(read(a, text, 2));
    CALL(lseek(a, 0, SEEK_CUR));
    CALL(lseek(a, -2, SEEK_END));
    CALL(lseek(a, -1, SEEK_CUR));
    CALL(lseek(a, -1, SEEK_SET));
    CALL(lseek(a, 0, 99));
    CALL(lseek(b, 0, SEEK_CUR));
    CALL(c = dup(a));
    CALL(lseek(c, 0, SEEK_CUR));
    CALL(lseek(c, 1, SEEK_SET));
    CALL(lseek(a, 0, SEEK_CUR));
    CALL(close(a));
    CALL(read(c, text, 1));
    SAY("'%c'", text[0]);
    CALL(lseek(c, 5000000000, SEEK_SET));
    CALL(read(c, text, 1));
    CALL(lseek(c, 8, SEEK_SET));
    CALL(write(c, "z", 1));
    CALL(read(b, text, sizeof text));
    SAY("the gap has %d %d", text[6], text[7]);
    MUST(close(b) == 0 && close(c) == 0 && remove("file") == 0);

    volatile size_t huge = (size_t)SSIZE_MAX + 1;

    a = open("/dev/null", O_RDWR);
    /* Linux looks at the address first. */
    CALL_OURS("-1 EINVAL", read(a, text, huge));
    CALL_OURS("-1 EINVAL", write(a, text, huge));
    MUST(close(a) == 0);
}

static void sizes(void)
{
    int a = make_file("file", "abcdef"), b = open("file", O_RDONLY), null = open("/dev/null", O_RDWR), ends[2];

    MUST(pipe(ends) == 0);
    CALL(ftruncate(a, 2));
    SAY("\"%s\"", content("file"));
    CALL(ftruncate(a, 9));
    CALL(lseek(b, 0, SEEK_END));
    CALL(lseek(a, 0, SEEK_CUR));
    CALL(ftruncate(b, 0));
    CALL(ftruncate(a, -1));
    CALL(ftruncate(null, 0));
    CALL(ftruncate(ends[1], 0));
    CALL(fsync(a));
    CALL(fdatasync(b));
    CALL(fsync(null));
    CALL(fsync(ends[0]));
    CALL(lseek(ends[0], 0, SEEK_CUR));
    MUST(close(a) == 0 && close(b) == 0 && close(null) == 0 && close(ends[0]) == 0 && close(ends[1]) == 0);
    MUST(remove("file") == 0);
}

static void at_the_end(void)
{
    int plain = make_file("file", "abc");
    int a = open("file", O_WRONLY | O_APPEND), b = open("file", O_WRONLY | O_APPEND);

    CALL(write(a, "1", 1));
    CALL(write(b, "2", 1));
    CALL(write(a, "3", 1));
    SAY("\"%s\"", content("file"));
    CALL((fcntl(a, F_GETFL) & (O_ACCMODE | O_APPEND)) == (O_WRONLY | O_APPEND));
    CALL(fcntl(plain, F_GETFL) & O_APPEND);
    CALL(fcntl(plain, F_SETFL, O_APPEND));
    CALL(write(plain, "4", 1));
    SAY("\"%s\"", content("file"));
    CALL(fcntl(plain, F_SETFL, 0));
    CALL(lseek(plain, 0, SEEK_SET));
    CALL(write(plain, "X", 1));
    SAY("\"%s\"", content("file"));
    /* The kernel writes at the end, which can't be changed once it is open. */
    CALL_OURS("-1 EINVAL", fcntl(a, F_SETFL, 0));
    MUST(close(plain) == 0 && close(a) == 0 && close(b) == 0 && remove("file") == 0);
}

static void in_parts(void)
{
    volatile int negative = -1, too_many = IOV_MAX + 1;
    char a[4] = "", b[4] = "", c[4] = "";
    struct iovec out[] = { { "ab", 2 }, { "", 0 }, { "cdefg", 5 } };
    struct iovec in[] = { { a, 3 }, { b, 0 }, { c, 3 } };
    int file = make_file("file", ""), ends[2];

    CALL(writev(file, out, 3));
    SAY("\"%s\"", content("file"));
    MUST(lseek(file, 0, SEEK_SET) == 0);
    CALL(readv(file, in, 3));
    SAY("\"%s\" \"%s\" \"%s\"", a, b, c);
    CALL(readv(file, in, 3));
    SAY("\"%s\" \"%s\"", a, c);
    CALL(readv(file, in, 3));
    CALL(readv(file, in, 0));
    CALL(writev(file, out, 0));
    CALL(readv(file, in, negative));
    CALL(writev(file, out, too_many));
    MUST(close(file) == 0 && remove("file") == 0 && pipe(ends) == 0);

    /* What is there, without waiting for the rest. */
    MUST(write(ends[1], "wxyz", 4) == 4);
    CALL(readv(ends[0], in, 3));
    SAY("\"%s\" \"%.1s\"", a, c);
    CALL(readv(ends[1], in, 3));
    CALL(writev(ends[0], out, 3));
    MUST(close(ends[0]) == 0 && close(ends[1]) == 0);
}

/* ---- dup and fcntl ---- */

static void duplicates(void)
{
    int a = make_file("file", "abcdef"), b = make_file("other", "");

    CALL(dup(a));
    CALL(dup2(a, 10));
    CALL(dup2(a, a));
    CALL(dup2(a, b));
    CALL(write(b, "X", 1));
    SAY("\"%s\"", content("file"));
    SAY("\"%s\"", content("other"));
    CALL(dup2(a, -1));
    CALL(dup2(a, 1 << 30));
    CALL(dup3(a, a, 0));
    CALL(dup3(a, 11, O_APPEND));
    CALL(dup3(a, 11, O_CLOEXEC));
    CALL(fcntl(11, F_GETFD));
    CALL(fcntl(a, F_DUPFD, 10));
    CALL(fcntl(a, F_DUPFD, 0));
    CALL(fcntl(a, F_DUPFD, -1));
    CALL(fcntl(a, F_DUPFD, 1 << 30));
    CALL(fcntl(a, F_DUPFD_CLOEXEC, 20));
    CALL(fcntl(20, F_GETFD));

    /* FD_CLOEXEC is of the number, and the others of what is open. */
    CALL(fcntl(a, F_SETFD, FD_CLOEXEC));
    CALL(fcntl(a, F_GETFD));
    CALL(dup2(a, 21));
    CALL(fcntl(21, F_GETFD));
    CALL(dup2(a, a));
    CALL(fcntl(a, F_GETFD));
    CALL(fcntl(a, F_SETFD, 0));
    CALL(fcntl(a, F_GETFD));
    CALL(fcntl(a, F_SETFL, O_APPEND));
    CALL((fcntl(21, F_GETFL) & O_APPEND) != 0);
    CALL(b = open("file", O_RDONLY | O_CLOEXEC));
    CALL(fcntl(b, F_GETFD));
    CALL((fcntl(21, F_GETFL) & O_ACCMODE) == O_RDWR);
    CALL(fcntl(a, 12345));

    for (int i = 3; i < 22; i++)
        close(i);
    CALL(open("/dev/null", O_RDONLY));
    MUST(close(3) == 0 && remove("file") == 0 && remove("other") == 0);
}

static void redirect(void)
{
    int before = dup(1), file = open("out", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    const char *text;

    printf("before\n");
    fflush(stdout);
    CALL(dup2(file, 1));
    CALL(close(file));
    printf("inside %d\n", 7);
    fflush(stdout);
    MUST(write(1, "raw\n", 4) == 4);
    CALL(dup2(before, 1));
    CALL(close(before));
    printf("after\n");
    fflush(stdout);
    text = content("out");
    CALL(strcmp(text, "inside 7\nraw\n"));
    MUST(remove("out") == 0);
}

/* ---- Pipes ---- */

static void pipes(void)
{
    static char much[300000];
    char text[20] = "";
    int ends[2] = { 50, 60 };
    ssize_t fits;

    CALL(pipe2(ends, O_APPEND));
    SAY("%d %d", ends[0], ends[1]);
    CALL(pipe(ends));
    SAY("%d %d", ends[0], ends[1]);
    CALL((fcntl(ends[0], F_GETFL) & O_ACCMODE) == O_RDONLY);
    CALL((fcntl(ends[1], F_GETFL) & O_ACCMODE) == O_WRONLY);
    CALL(write(ends[1], "ab", 2));
    CALL(write(ends[1], "cd", 2));
    CALL(read(ends[0], text, 3));
    SAY("\"%s\"", text);
    CALL(read(ends[1], text, 1));
    CALL(write(ends[0], "x", 1));
    CALL(read(ends[0], text, 0));
    CALL(write(ends[1], "", 0));
    CALL(close(ends[1]));
    CALL(read(ends[0], text, 9));
    CALL(read(ends[0], text, 9));
    CALL(read(ends[0], text, 9));
    MUST(close(ends[0]) == 0);

    CALL(pipe2(ends, O_NONBLOCK | O_CLOEXEC));
    CALL(fcntl(ends[0], F_GETFD));
    CALL(fcntl(ends[1], F_GETFD));
    CALL(fcntl(ends[0], F_GETFL) == (O_RDONLY | O_NONBLOCK));
    CALL(fcntl(ends[1], F_GETFL) == (O_WRONLY | O_NONBLOCK));
    CALL(read(ends[0], text, 1));

    /* How much fits isn't the same. */
    fits = write(ends[1], much, sizeof much);
    CALL(fits > 0 && fits < (ssize_t)sizeof much);
    CALL(write(ends[1], much, 1));
    while (fits > 0) {
        ssize_t got = read(ends[0], much, sizeof much);

        MUST(got > 0);
        fits -= got;
    }
    CALL(read(ends[0], text, 1));
    MUST(write(ends[1], "x", 1) == 1);
    CALL(fcntl(ends[0], F_SETFL, 0));
    CALL(read(ends[0], text, 1));
    MUST(close(ends[1]) == 0 && close(ends[0]) == 0);
}

#define MUCH (1024 * 1024)

/* Any pattern whose mistakes show. */
static char byte_at(int i)
{
    return (char)(i * 7 + i / 251);
}

static int write_much(void)
{
    char part[3000];

    for (int done = 0; done < MUCH;) {
        int size = MUCH - done < (int)sizeof part ? MUCH - done : (int)sizeof part;

        for (int i = 0; i < size; i++)
            part[i] = byte_at(done + i);
        if (write(1, part, (size_t)size) != size)
            return 1;
        done += size;
    }
    return 9;
}

static void with_a_child(void)
{
    char text[40], part[5000];
    int ends[2], null = open("/dev/null", O_RDONLY), done = 0, wrong = 0, child;
    ssize_t got;

    MUST(pipe2(ends, O_CLOEXEC) == 0);
    child = start_itself("w", "", null, ends[1]);
    MUST(close(ends[1]) == 0);
    while ((got = read(ends[0], part, sizeof part)) > 0) {
        for (int i = 0; i < got; i++)
            wrong += part[i] != byte_at(done + i);
        done += (int)got;
    }
    SAY("%d bytes, %d wrong, then %d", done, wrong, (int)got);
    CALL(result_of_child(child));
    MUST(close(ends[0]) == 0);

    snprintf(text, sizeof text, "%d", (int)getpid());
    CALL(result_of_child(start_itself("p", text, null, null)));

    /* They share the position. */
    int file = make_file("file", "abcdef");

    CALL(result_of_child(start_itself("r", "", file, null)));
    CALL(read(file, text, 9));
    MUST(close(file) == 0 && close(null) == 0 && remove("file") == 0);
}

static int read_one(void)
{
    char byte = 0;

    return read(0, &byte, 1) == 1 ? byte : 1;
}

/* ---- Arguments and paths ---- */

#define MOST_WORDS 8

static void options_of(const char *letters, const char *line, const struct option *names)
{
    char copy[80], said_text[200] = "", *args[MOST_WORDS + 2] = { "test" }, *save;
    int count = 1, found;

    strcpy(copy, line);
    for (char *word = strtok_r(copy, " ", &save); word; word = strtok_r(NULL, " ", &save))
        args[count++] = word;
    optind = 0; /* from the start, in both */
    opterr = 0;
    while (optarg = NULL, (found = names ? getopt_long(count, args, letters, names, NULL) : getopt(count, args, letters)) != -1) {
        size_t at = strlen(said_text);
        bool has_text = found != '?' && found != ':' && optarg;

        snprintf(said_text + at, sizeof said_text - at, " %c", found);
        at += 2;
        if (found == '?' || found == ':')
            snprintf(said_text + at, sizeof said_text - at, "(%c)", optopt ? optopt : '-');
        else if (has_text)
            snprintf(said_text + at, sizeof said_text - at, "=%s", optarg);
    }
    /* When the last option lacks its value, POSIX wants optind past the end, as ours is. Linux leaves it at the end. */
    if (optind < count)
        SAY("\"%s\" \"%s\":%s, then %d %s", letters, line, said_text, optind, args[optind]);
    else
        SAY("\"%s\" \"%s\":%s, then the end", letters, line, said_text);
}

/* What it writes in 2. */
static void option_message(void)
{
    char *args[] = { "test", "-x", NULL };
    int before = dup(2), file = open("messages", O_WRONLY | O_CREAT | O_TRUNC, 0644);

    MUST(dup2(file, 2) == 2 && close(file) == 0);
    optind = 0;
    opterr = 1;
    CALL(getopt(2, args, "ab") == '?');
    MUST(dup2(before, 2) == 2 && close(before) == 0);
    /* The words are each library's own. */
    SAY_OURS("0", "%s", RESULT(strcmp(content("messages"), "test: unrecognized option: x\n") != 0));
    MUST(remove("messages") == 0);
}

static void options(void)
{
    static const char *const lines[] = { "", "-a", "-ab", "-a -b file", "-c value -a", "-cvalue x", "-c", "-abc", "-x",
                                         "-a -- -b", "-", "-a - -b", "-d -a", "-dtext", "-ax file" };
    static const struct option names[] = { { "all", no_argument, NULL, 'a' },
                                           { "count", required_argument, NULL, 'c' },
                                           { "color", optional_argument, NULL, 'd' },
                                           { NULL, 0, NULL, 0 } };
    static const char *const long_lines[] = { "--all", "--count 5 x", "--count=5", "--count", "--color", "--color=red x",
                                              "--al", "--co", "--all=1", "--none", "one --all two -a", "-a -- --all" };

    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        options_of("+abc:d::", lines[i], NULL); /* +: glibc too then stops at the first that isn't an option */
        options_of("+:abc:", lines[i], NULL);
    }
    for (size_t i = 0; i < sizeof long_lines / sizeof long_lines[0]; i++) {
        options_of("abc:d::", long_lines[i], names);
        options_of(":abc:d::", long_lines[i], names);
    }
}

static void paths(void)
{
    static const char *const all[] = { "", "/", "a", "a/", "/a", "/a/", "a/b", "/a/b/", "a//b//", ".", "..", "a/.." };
    char text[] = "ro,size=5,,other=1,size", *at = text, *value;
    char *const keys[] = { "ro", "size", NULL };

    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        char one[20], two[20];

        strcpy(one, all[i]);
        strcpy(two, all[i]);
        SAY("\"%s\": %s in %s", all[i], basename(one), dirname(two)); /* each its own copy */
    }
    while (*at) {
        int key = getsubopt(&at, keys, &value);

        SAY("getsubopt %d %s", key, key >= 0 && value ? value : "-");
    }
}

static void waits(void)
{
    CALL(sleep(0));
    CALL(usleep(0));
    CALL(usleep(1500));
}

static int compare(void)
{
    compare_begin();
    numbers();
    opening();
    positions();
    sizes();
    at_the_end();
    in_parts();
    duplicates();
    redirect();
    pipes();
    with_a_child();
    options();
    option_message();
    paths();
    waits();
    return compare_end();
}

/* ---- Only for us ---- */

#ifndef ON_LINUX

#include "shared/calls.h"

/* With these labels, as the library will start programs (8.3.1.3). */
static int start_with(const char *letter, const InheritedResource *given, int count)
{
    const char *args[] = { "again", letter, NULL };
    const ProcessDescription program = { .path = ITSELF, .args = args, .resources = given, .resource_count = count };
    int child;

    MUST(kernel_call(CALL_PROCESS_START, (long)&program, (long)&child, 0, 0, 0, 0) == OK);
    MUST(b2h_process_add_child(child) == OK);
    return child;
}

static int given_child(const char *which)
{
    char text[8];

    if (*which == 'A')
        MUST(descriptors_ask_all() == 0);
    MUST(open("/dev/null", O_RDWR) == 4 && open("/dev/null", O_RDWR) == 5 && open("/dev/null", O_RDWR) == 6);
    MUST(open("/dev/null", O_RDWR) == 8); /* 3 and 7 are there */
    MUST(read(3, text, 2) == 2 && memcmp(text, "ab", 2) == 0 && lseek(3, 0, SEEK_CUR) == 2);
    MUST(lseek(3, -9, SEEK_SET) == -1 && errno == EINVAL);
    errno = ENOENT; /* a write that goes well leaves it, also the first one, which asks whether 7 is a socket */
    MUST(write(7, "back", 4) == 4 && errno == ENOENT && fcntl(7, F_GETFD) == 0);

    /* Only the kernel knows for what each is open. */
    MUST(write(3, "x", 1) == -1 && errno == EBADF && read(7, text, 1) == -1 && errno == EBADF);
    MUST(ftruncate(3, 0) == -1 && errno == EINVAL);
    MUST(close(3) == 0 && open("/dev/null", O_RDWR) == 3 && dup2(3, 7) == 7 && close(7) == 0 && dup(3) == 7);
    return 0;
}

static int given(void)
{
    char text[8];
    int file = make_file("/tmp/given", "abcdef"), ends[2], to_read;

    MUST(close(file) == 0 && (to_read = open("/tmp/given", O_RDONLY)) >= 0 && pipe(ends) == 0);

    const InheritedResource resources[] = { { "3", HANDLE(descriptor_stream(to_read)) },
                                            { "7", HANDLE(descriptor_stream(ends[1])) } };

    for (const char *letter = "H\0A\0"; *letter; letter += 2) {
        MUST(lseek(to_read, 0, SEEK_SET) == 0);
        MUST(result_of_child(start_with(letter, resources, 2)) == 0);
        MUST(read(ends[0], text, sizeof text) == 4 && memcmp(text, "back", 4) == 0);
        MUST(lseek(to_read, 0, SEEK_CUR) == 2);
    }
    MUST(close(ends[1]) == 0 && read(ends[0], text, 1) == 0 && remove("/tmp/given") == 0);
    return 0;
}

/* A write that nobody will read ends it, whoever does it. */
static int nobody_reads_child(const char *which)
{
    char byte;

    MUST(read(0, &byte, 1) == 0);
    if (*which == 'X') {
        write(1, "x", 1);
    } else {
        printf("x");
        fflush(stdout);
    }
    return 5;
}

static int nobody_reads(void)
{
    for (const char *letter = "X\0Y\0"; *letter; letter += 2) {
        int input[2], output[2], child;
        B2hEnd end;

        MUST(pipe(input) == 0 && pipe(output) == 0);
        child = start_itself(letter, "", input[0], output[1]);
        MUST(close(output[0]) == 0 && close(output[1]) == 0 && close(input[1]) == 0 && close(input[0]) == 0);
        MUST(b2h_process_wait(child, &end, 20000) == OK && end.how == B2H_STOPPED);
    }
    return 0;
}

static int many(void)
{
    int ends[2] = { -7, -7 };

    for (int i = 3; i < DESCRIPTORS_MOST; i++)
        MUST(open("/dev/null", O_RDONLY) == i);
    MUST(dup(3) == -1 && errno == EMFILE && open("/tmp/not-made", O_WRONLY | O_CREAT, 0644) == -1 && errno == EMFILE);
    MUST(fcntl(3, F_DUPFD, 5) == -1 && errno == EMFILE && open("/tmp", O_RDONLY) == -1 && errno == EMFILE);
    MUST(pipe(ends) == -1 && errno == EMFILE && ends[0] == -7);
    MUST(close(1023) == 0 && pipe(ends) == -1 && errno == EMFILE && ends[0] == -7); /* room for one */
    MUST(dup2(3, 1023) == 1023 && close(500) == 0 && dup(3) == 500 && dup2(3, 1024) == -1 && errno == EBADF);
    for (int i = 0; i < DESCRIPTORS_MOST; i++)
        MUST(close(i) == 0);
    return 0;
}

static int sleeps(void)
{
    int64_t start, end;

    MUST(b2h_clock_uptime(&start) == OK && usleep(30000) == 0 && b2h_clock_uptime(&end) == OK);
    MUST(end - start >= 30000 && sleep(1) == 0 && b2h_clock_uptime(&start) == OK && start - end >= 1000000);
    return 0;
}

/* What test/kernel/posix.c measures, less the time of 'N'. */
#define TIMES 10000

static int measure(char what)
{
    int file = make_file("/tmp/measure", "x"), other = open("/dev/null", O_RDWR);
    Stream *stream = descriptor_stream(file);
    char byte;

    switch (what) {
    case 'D':
        for (int i = 0; i < TIMES; i++)
            MUST(dup2(file, other) == other);
        break;
    case 'R':
        for (int i = 0; i < TIMES; i++)
            MUST(read(other, &byte, 1) == 0);
        break;
    case 'S':
        stream = descriptor_stream(other);
        for (int i = 0; i < TIMES; i++)
            MUST(res2h_stream_read(stream, &byte, 1, NULL, FOREVER) == ERROR_STREAM_END);
        break;
    case 'Q': MUST(descriptors_ask_all() == 0); break;
    }
    MUST(close(file) == 0 && remove("/tmp/measure") == 0);
    return 0;
}

static int only_ours(const char *which)
{
    switch (*which) {
    case 'h': return given();
    case 'H':
    case 'A': return given_child(which);
    case 'x': return nobody_reads();
    case 'X':
    case 'Y': return nobody_reads_child(which);
    case 'm': return many();
    case 's': return sleeps();
    default: return measure(*which);
    }
}

#endif

int main(int count, char **args)
{
    const char *letter = count > 1 ? args[1] : "";

    switch (*letter) {
    case '\0': return compare();
    case 'w': return write_much();
    case 'p': return getppid() == atoi(args[2]);
    case 'r': return read_one();
    }
#ifndef ON_LINUX
    return only_ours(letter);
#else
    return 1;
#endif
}
