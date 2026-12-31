/* Uses the `shared` of programs and threads, in the way that the letter of the second argument says. Returns 0, or
 * the line of the first thing that wasn't as it should, which it also logs: the test can't see the result of a
 * program that another started. */
#include "resources.h"

#include <stdatomic.h>
#include <string.h> /* gcc-calls.c has these functions */

#define BAD ((void *)8)
#define SELF "/tmp/use-shared.prog"
#define GO "/shared/go"             /* the test writes here when a program that waits must go on */
#define REQUESTS "/shared/requests" /* of the server */
#define PIPE_BYTES (1024 * 1024)
#define SMALL 4096
#ifdef __riscv
#define ROUNDS 10000
#else
#define ROUNDS 50000 /* by each of two threads */
#endif

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

/* ---- Help ---- */

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static size_t length_of(const char *text)
{
    size_t length = 0;

    while (text[length])
        length++;
    return length;
}

static char *add_text(char *to, const char *text)
{
    size_t length = length_of(text);

    memcpy(to, text, length + 1);
    return to + length;
}

static char *add_number(char *to, int number)
{
    char digits[12], *at = digits + sizeof digits - 1;

    *at = '\0';
    do
        *--at = (char)('0' + number % 10);
    while ((number /= 10));
    return add_text(to, at);
}

typedef struct {
    char text[80];
} Path;

/* In the `shared` of this program, or of one of its threads. inside: "", or a name after a "/". */
static Path own(const char *inside)
{
    Path path;

    add_text(add_text(add_number(add_text(path.text, "/proc/"), process_own()->number), "/shared"), inside);
    return path;
}

static Path of_thread(int number, const char *inside)
{
    Path path;
    char *at = add_text(add_number(add_text(path.text, "/proc/"), process_own()->number), "/threads/");

    add_text(add_text(add_number(at, number), "/shared"), inside);
    return path;
}

static Error exists(const char *path)
{
    Block *b;
    Error e = block_open(path, OPEN_READ, &b);

    if (e == OK)
        block_close(b);
    return e;
}

/* Says that it is ready, and returns the letter that the test then sends. */
static char wait_go(void)
{
    Stream *go;
    char letter = '\0';

    if (stream_open(GO, OPEN_READ, &go, 0) != OK)
        return letter;
    LOG("waiting");
    stream_read(go, &letter, 1, NULL, FOREVER);
    return letter;
}

static int end_as(char how)
{
    if (how == 'c')
        *(volatile int *)BAD = 1;
    if (how == 's')
        sleep_ms(FOREVER);
    return 0;
}

/* ---- A server and its client ---- */

static int serve(void)
{
    Stream *requests, *answers;
    char path[80];
    size_t size;

    NEED(create_stream("/shared", "requests", false, sizeof path - 1) == OK);
    NEED(stream_open(REQUESTS, OPEN_READ, &requests, 0) == OK);
    LOG("waiting");
    NEED(stream_read(requests, path, sizeof path - 1, &size, FOREVER) == OK);
    path[size] = '\0';
    NEED(stream_open(path, OPEN_WRITE, &answers, 0) == OK);
    NEED(stream_write(answers, "answer", 6, NULL, 0) == OK);
    return 0;
}

static int ask(void)
{
    Stream *requests, *answers;
    Path path = own("/answers");
    char text[20];
    size_t size;

    NEED(create_stream(own("").text, "answers", false, sizeof text) == OK);
    NEED(stream_open(path.text, OPEN_READ, &answers, 0) == OK);
    NEED(stream_open(REQUESTS, OPEN_WRITE, &requests, 0) == OK);
    NEED(stream_write(requests, path.text, length_of(path.text), NULL, 0) == OK);
    NEED(stream_read(answers, text, sizeof text, &size, FOREVER) == OK);
    NEED(size == 6 && memcmp(text, "answer", 6) == 0);
    return 0;
}

/* ---- What ends with its owner ---- */

/* Has one of each, and ends as it is told. */
static int own_all(void)
{
    Path folder = own("");
    Database *db;
    Stream *mine;

    NEED(create_stream(folder.text, "queue", false, 16) == OK);
    NEED(create_stream(folder.text, "pipe", true, 0) == OK);
    NEED(create_block(folder.text, "block", SMALL) == OK);
    NEED(db_open(folder.text, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_set_empty(db, "data", DB_OBJECT) == OK && db_set_text(db, "data/type", "database") == OK);
    NEED(db_set_empty(db, "folder", DB_OBJECT) == OK && db_set_text(db, "folder/type", "folder") == OK);
    NEED(res_flush(HANDLE(db), NULL) == OK);
    NEED(stream_open(own("/pipe").text, OPEN_WRITE, &mine, 0) == OK);
    NEED(stream_write(mine, "last", 4, NULL, 0) == OK);
    NEED(stream_open(own("/queue").text, OPEN_READ, &mine, 0) == OK);
    return end_as(wait_go());
}

/* Waits for a stream until it is gone: to read, to write, or in res_wait. */
static int wait_gone(const char *path, char how)
{
    Stream *s;
    Wait wait;
    char text[16] = "";
    Error e = OK;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK);
    while (how == 'w' && e == OK)
        e = stream_write(s, text, sizeof text, NULL, 0);
    NEED(e == (how == 'w' ? ERROR_TIME_LIMIT : OK));
    LOG("waiting");
    if (how == 'w') {
        NEED(stream_write(s, text, sizeof text, NULL, FOREVER) == ERROR_GONE);
    } else if (how == 'r') {
        NEED(stream_read(s, text, sizeof text, NULL, FOREVER) == ERROR_GONE);
    } else {
        wait = (Wait){ HANDLE(s), WAIT_READ, false };
        NEED(res_wait(&wait, 1, FOREVER) == OK && wait.ready);
    }
    NEED(stream_read(s, text, sizeof text, NULL, 0) == ERROR_GONE);
    NEED(stream_write(s, text, sizeof text, NULL, 0) == ERROR_GONE);
    return 0;
}

/* The block and the database of another program, before and after its end. folder: its `shared`. */
static int keep_using(const char *folder)
{
    Path path;
    Block *b;
    Database *db;
    void *memory;
    int64_t number;

    add_text(add_text(path.text, folder), "/block");
    NEED(block_open(path.text, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
    volatile char *bytes = memory;
    bytes[SMALL - 1] = 'a';
    add_text(add_text(path.text, folder), "/data");
    NEED(db_open(path.text, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_set_int(db, "number", 7) == OK && res_flush(HANDLE(db), NULL) == OK);
    NEED(wait_go() == 'g');

    NEED(bytes[SMALL - 1] == 'a' && bytes[0] == '\0');
    bytes[0] = 'b';
    char letter;
    NEED(block_read(b, 0, &letter, 1, NULL) == OK && letter == 'b');
    NEED(db_get_int(db, "number", &number) == OK && number == 7);
    NEED(db_set_int(db, "number", 8) == OK && res_flush(HANDLE(db), NULL) == OK);
    NEED(exists(path.text) == ERROR_FILE_NOT_FOUND);
    return 0;
}

/* Creates in the folder of another. */
static int create_there(const char *folder)
{
    Path path;

    NEED(create_stream(folder, "visitor", false, 16) == OK);
    add_text(add_text(path.text, folder), "/visitor");
    return wait_gone(path.text, 'r');
}

/* ---- a | b, whose parent ends as soon as they have started ---- */

static char data[1000];

static Error start_with(const char *letter, const char *label, Stream *stream)
{
    const char *args[] = { "use-shared", letter, NULL };
    const InheritedResource resource = { label, HANDLE(stream) };
    int number;

    return process_start(&(ProcessDescription){ .path = SELF, .args = args, .resources = &resource,
                                                .resource_count = 1 }, &number);
}

static int start_both(void)
{
    Stream *from, *to;

    NEED(create_stream(own("").text, "pipe", true, 0) == OK);
    NEED(stream_open(own("/pipe").text, OPEN_READ, &from, 0) == OK);
    NEED(stream_open(own("/pipe").text, OPEN_WRITE, &to, 0) == OK);
    NEED(start_with("a", "output", to) == OK && start_with("b", "input", from) == OK);
    return 0;
}

static int produce(void)
{
    Stream *output;

    NEED(get_inherited_stream("output", &output) == OK);
    for (int done = 0; done < PIPE_BYTES; done += (int)sizeof data) {
        size_t left = (size_t)(PIPE_BYTES - done);

        for (int i = 0; i < (int)sizeof data; i++)
            data[i] = (char)((done + i) % 251);
        NEED(stream_write(output, data, left < sizeof data ? left : sizeof data, NULL, FOREVER) == OK);
    }
    return 0;
}

static int consume(void)
{
    Stream *input;
    size_t got;
    int all = 0;
    Error e;

    NEED(get_inherited_stream("input", &input) == OK);
    while ((e = stream_read(input, data, sizeof data, &got, FOREVER)) == OK)
        for (size_t i = 0; i < got; i++, all++)
            NEED(data[i] == (char)(all % 251));
    NEED(e == ERROR_STREAM_END && all == PIPE_BYTES);
    LOG("all came");
    return 0;
}

/* ---- Threads ---- */

static unsigned counted; /* with the mutex */
static atomic_int over;

static int count(void)
{
    Block *mutex;

    NEED(block_open(of_thread(1, "/mutex").text, OPEN_WRITE, &mutex) == OK);
    for (int i = 0; i < ROUNDS; i++) {
        NEED(res_lock(HANDLE(mutex), FOREVER, NULL) == OK);
        counted = counted + 1;
        NEED(res_unlock(HANDLE(mutex)) == OK);
    }
    return 0;
}

static void count_too(void *result)
{
    *(int *)result = count();
    atomic_store(&over, 1);
}

/* Counts with two threads, and then crashes with the mutex. */
static int use_mutex(void)
{
    static int result = -1;
    Block *mutex;

    NEED(create_block(of_thread(1, "").text, "mutex", 0) == OK);
    NEED(thread_start("counting", count_too, &result, 0, NULL) == OK);
    NEED(count() == 0);
    while (!atomic_load(&over))
        sleep_ms(1);
    NEED(result == 0 && counted == 2 * ROUNDS);
    NEED(block_open(of_thread(1, "/mutex").text, OPEN_WRITE, &mutex) == OK);
    NEED(res_lock(HANDLE(mutex), FOREVER, NULL) == OK);
    return end_as(wait_go());
}

static int take_mutex(const char *path)
{
    Block *mutex;
    bool died = false;

    NEED(block_open(path, OPEN_WRITE, &mutex) == OK);
    NEED(res_lock(HANDLE(mutex), 0, &died) == ERROR_TIME_LIMIT);
    LOG("waiting");
    NEED(res_lock(HANDLE(mutex), FOREVER, &died) == OK && died);
    return 0;
}

static _Atomic(char *) buffer; /* on the stack of the other thread */

static void own_stream(void *unused)
{
    char there[16];

    (void)unused;
    if (create_stream(of_thread(thread_number(), "").text, "queue", false, 16) != OK)
        fail(__LINE__);
    atomic_store(&buffer, there);
    while (!atomic_load(&over))
        sleep_ms(1);
    sleep_ms(20); /* until main waits in its read, or most times */
}

/* A thread that ends while main reads from its stream, into its stack. */
static int outlive_thread(void)
{
    Stream *s;
    Path path;
    int number;

    NEED(thread_start("owner", own_stream, NULL, 0, &number) == OK);
    while (!atomic_load(&buffer))
        sleep_ms(1);
    path = of_thread(number, "/queue");
    NEED(create_block(own("").text, "stays", 0) == OK);
    NEED(stream_open(path.text, OPEN_READ, &s, 0) == OK);
    atomic_store(&over, 1);
    NEED(stream_read(s, atomic_load(&buffer), 16, NULL, FOREVER) == ERROR_GONE);
    Error e;
    while ((e = exists(path.text)) == ERROR_GONE) /* it is still ending */
        sleep_ms(1);
    NEED(e == ERROR_FILE_NOT_FOUND && exists(own("/stays").text) == OK);
    NEED(create_block(of_thread(1, "").text, "new", 0) == OK);
    return 0;
}

/* ---- Other ---- */

static int turn_into_another(void)
{
    const char *args[] = { "use-shared", "K", NULL };

    NEED(create_block(own("").text, "stays", 1) == OK && create_block(of_thread(1, "").text, "goes", 1) == OK);
    process_replace(&(ProcessDescription){ .path = SELF, .args = args });
    return fail(__LINE__);
}

static int look_after(void)
{
    NEED(exists(own("/stays").text) == OK);
    NEED(exists(of_thread(1, "/goes").text) == ERROR_FILE_NOT_FOUND);
    NEED(create_block(of_thread(1, "").text, "goes", 1) == OK);
    NEED(exists(of_thread(1, "/goes").text) == OK);
    return 0;
}

static int listen_by_name(void)
{
    Stream *commands;
    char text[8];
    size_t size;

    NEED(process_register("player/1") == OK);
    NEED(create_stream("/proc/player/1/shared", "commands", false, sizeof text) == OK);
    NEED(stream_open(own("/commands").text, OPEN_READ, &commands, 0) == OK);
    LOG("waiting");
    NEED(stream_read(commands, text, sizeof text, &size, FOREVER) == OK);
    NEED(size == 4 && memcmp(text, "play", 4) == 0);
    return 0;
}

/* The signals of a program that ends meanwhile. */
static int write_signals(const char *path)
{
    Stream *s;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK && stream_write(s, "hello", 5, NULL, 0) == OK);
    NEED(wait_go() == 'g');
    NEED(stream_write(s, "stop", 4, NULL, 0) == ERROR_GONE && stream_write(s, "a", 1, NULL, 0) == ERROR_GONE);
    return 0;
}

/* One of each, also of the thread, some still open. */
static int create_and_end(char how)
{
    Path folder = own("");
    Database *db;
    Block *b;

    NEED(create_stream(folder.text, "stream", how == 'f', 0) == OK);
    NEED(create_block(folder.text, "block", 100) == OK);
    NEED(create_block(of_thread(1, "").text, "mutex", 0) == OK);
    NEED(block_open(own("/block").text, OPEN_WRITE, &b) == OK);
    NEED(db_open(folder.text, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_set_empty(db, "data", DB_OBJECT) == OK && db_set_text(db, "data/type", "database") == OK);
    NEED(res_flush(HANDLE(db), NULL) == OK);
    return end_as(how);
}

int main(int argc, char **argv)
{
    const char *path = argc > 2 ? argv[2] : "";
    const char *more = argc > 3 ? argv[3] : "";

    switch (argc > 1 ? argv[1][0] : '\0') {
    case 'S': return serve();
    case 'C': return ask();
    case 'o': return own_all();
    case 'w': return wait_gone(path, more[0]);
    case 'u': return keep_using(path);
    case 'v': return create_there(path);
    case 'p': return start_both();
    case 'a': return produce();
    case 'b': return consume();
    case 'm': return use_mutex();
    case 'M': return take_mutex(path);
    case 't': return outlive_thread();
    case 'R': return turn_into_another();
    case 'K': return look_after();
    case 'n': return listen_by_name();
    case 's': return write_signals(path);
    case 'e': return create_and_end(path[0]);
    }
    return fail(__LINE__);
}
