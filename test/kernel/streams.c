/* Streams, and waiting for them, with a module of the test's own. */
#include "stream.h"

#include "part.h"
#include "resolver.h"
#include "resolver/waits.h"
#include "test.h"
#include "utilities/queue.h"

/* ---- /dev/test: bytes, messages, everyone, and some that misbehave ---- */

#define ROOM 8       /* bytes in `bytes`, messages in `messages`, numbers kept in `everyone` */
#define MESSAGE_MAX 32

typedef struct {
    char text[MESSAGE_MAX], sender[SENDER_SIZE];
    size_t size;
} Message;

/* The module's own lock, which it holds while it calls resolver_ready. */
static Lock module_lock;
static char bytes_memory[ROOM];
static Message message_memory[ROOM];
static Queue bytes, messages;
static uint64_t numbers; /* written in `everyone` so far: the last ROOM are kept */
static atomic_int inside_read, inside_write; /* to see that they take turns */
static atomic_uint restless_reads;
static atomic_int closes;

static void begin_alone(atomic_int *inside)
{
    CHECK(atomic_fetch_add(inside, 1) == 0);
    lock(&module_lock);
}

static Error end_alone(atomic_int *inside, Error e)
{
    unlock(&module_lock);
    atomic_fetch_sub(inside, 1);
    return e;
}

static void count_close(Resource *resource)
{
    (void)resource;
    atomic_fetch_add(&closes, 1);
}

static Error read_bytes(Resource *r, uint64_t *position, void *to, size_t size, size_t *got,
                        char *sender)
{
    (void)position;
    (void)sender;
    begin_alone(&inside_read);
    if (bytes.count == 0)
        return end_alone(&inside_read, ERROR_NOTHING_NOW);
    if (to) {
        while (*got < size && queue_take(&bytes, (char *)to + *got))
            (*got)++;
        resolver_ready(r);
    }
    return end_alone(&inside_read, OK);
}

static Error write_bytes(Resource *r, const void *from, size_t size, size_t *written)
{
    begin_alone(&inside_write);
    if (bytes.count == bytes.capacity)
        return end_alone(&inside_write, ERROR_NOTHING_NOW);
    if (from) {
        while (*written < size && queue_add(&bytes, (const char *)from + *written))
            (*written)++;
        resolver_ready(r);
    }
    return end_alone(&inside_write, OK);
}

static Resource bytes_resource = {
    .type = RESOURCE_STREAM, .read = read_bytes, .write = write_bytes, .close = count_close
};

static Error read_message(Resource *r, uint64_t *position, void *to, size_t size, size_t *got,
                          char *sender)
{
    static atomic_int inside; /* another resource, so other turns */

    (void)position;
    begin_alone(&inside);
    if (messages.count == 0)
        return end_alone(&inside, ERROR_NOTHING_NOW);
    if (!to)
        return end_alone(&inside, OK);
    const Message *m = &message_memory[messages.first];
    *got = m->size;
    if (m->size > size)
        return end_alone(&inside, ERROR_STREAM_MESSAGE_TOO_LONG);
    memcpy(to, m->text, m->size);
    if (sender)
        strcpy(sender, m->sender);
    queue_take(&messages, NULL);
    resolver_ready(r);
    return end_alone(&inside, OK);
}

static Error write_message(Resource *r, const void *from, size_t size, size_t *written)
{
    static atomic_int inside;
    Message m = { .size = size, .sender = "10.0.0.5:53" };

    begin_alone(&inside);
    if (messages.count == messages.capacity)
        return end_alone(&inside, ERROR_NOTHING_NOW);
    if (!from)
        return end_alone(&inside, OK);
    if (size > MESSAGE_MAX)
        return end_alone(&inside, ERROR_BAD_REQUEST);
    memcpy(m.text, from, size);
    queue_add(&messages, &m);
    *written = size;
    resolver_ready(r);
    return end_alone(&inside, OK);
}

static Resource messages_resource = {
    .type = RESOURCE_STREAM, .read = read_message, .write = write_message, .close = count_close
};

/* The position is the number that comes next. */
static Error read_everyone(Resource *r, uint64_t *position, void *to, size_t size, size_t *got,
                           char *sender)
{
    static atomic_int inside;

    (void)r;
    (void)sender;
    begin_alone(&inside);
    if (*position + ROOM < numbers) {
        *position = numbers - ROOM;
        return end_alone(&inside, ERROR_STREAM_LOST);
    }
    if (*position == numbers)
        return end_alone(&inside, ERROR_NOTHING_NOW);
    if (to) {
        CHECK(size == sizeof *position);
        memcpy(to, position, sizeof *position);
        *got = sizeof *position;
        (*position)++;
    }
    return end_alone(&inside, OK);
}

static Resource everyone_resource = {
    .type = RESOURCE_STREAM, .read = read_everyone, .close = count_close
};

static void add_number(void)
{
    lock(&module_lock);
    numbers++;
    resolver_ready(&everyone_resource);
    unlock(&module_lock);
}

/* What it says it hasn't comes at once, before the reader can sleep. */
static Error read_restless(Resource *r, uint64_t *position, void *to, size_t size, size_t *got,
                           char *sender)
{
    (void)position;
    (void)sender;
    CHECK(to && size > 0);
    if (atomic_fetch_add(&restless_reads, 1) % 2 == 0) {
        resolver_ready(r);
        return ERROR_NOTHING_NOW;
    }
    *got = 1;
    return OK;
}

static Error read_end(Resource *r, uint64_t *position, void *to, size_t size, size_t *got,
                      char *sender)
{
    (void)r;
    (void)position;
    (void)to;
    (void)size;
    (void)got;
    (void)sender;
    return ERROR_STREAM_END;
}

static Resource restless_resource = { .type = RESOURCE_STREAM, .read = read_restless };
static Resource ended_resource = { .type = RESOURCE_STREAM, .read = read_end };
static Resource deaf_resource = { .type = RESOURCE_STREAM };
static Resource database = { .type = RESOURCE_DATABASE }, folder = { .type = RESOURCE_FOLDER },
                block = { .type = RESOURCE_BLOCK }, file = { .type = RESOURCE_FILE };

static const struct {
    const char *inside;
    Resource *resource;
} things[] = {
    { "", &folder }, { "bytes", &bytes_resource }, { "messages", &messages_resource },
    { "everyone", &everyone_resource }, { "restless", &restless_resource },
    { "ended", &ended_resource }, { "deaf", &deaf_resource }, { "database", &database },
    { "block", &block }, { "file", &file },
};

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    (void)how;
    for (size_t i = 0; i < sizeof things / sizeof things[0]; i++)
        if (strcmp(things[i].inside, inside) == 0) {
            *resource = things[i].resource;
            return OK;
        }
    return ERROR_FILE_NOT_FOUND;
}

/* ---- Help ---- */

/* The resolver asks before each sleep, so it also tells that a thread is about to wait. */
static atomic_int sleeps;
static _Atomic(Thread *) stopped_thread;

static bool is_stopped(void)
{
    atomic_fetch_add(&sleeps, 1);
    return thread_self() == atomic_load(&stopped_thread);
}

static Stream *open_stream(const char *path)
{
    Stream *stream;
    Error e = stream_open(path, OPEN_WRITE, &stream, FOREVER);

    CHECK(e == OK && stream);
    if (e != OK)
        test_end();
    return stream;
}

static void empty_streams(void)
{
    lock(&module_lock);
    queue_init(&bytes, bytes_memory, 1, ROOM);
    queue_init(&messages, message_memory, sizeof(Message), ROOM);
    unlock(&module_lock);
}

static bool reads(Stream *stream, const char *text)
{
    char got[MESSAGE_MAX];
    size_t size;

    return stream_read(stream, got, sizeof got, &size, 0) == OK && size == strlen(text) &&
           memcmp(got, text, size) == 0;
}

static bool writes(Stream *stream, const char *text)
{
    size_t written;

    return stream_write(stream, text, strlen(text), &written, 0) == OK && written == strlen(text);
}

/* A call in a thread of its own. */
typedef struct {
    enum { READ, WRITE, WAIT } what;
    Stream *stream;
    char *memory;
    size_t size;
    uint32_t limit_ms;
    StreamWait *waits;
    int count; /* of waits */
    Thread *thread;
    Error error;
    size_t moved;
    uint64_t took_us;
    atomic_bool over;
} Call;

#define MOVE(read_or_write, from_stream, bytes_moved, how_many, limit) \
    { .what = read_or_write, .stream = from_stream, .memory = bytes_moved, .size = how_many, \
      .limit_ms = limit }

static void run_call(void *arg)
{
    Call *c = arg;
    uint64_t start = time_now_us();

    switch (c->what) {
    case READ:
        c->error = stream_read(c->stream, c->memory, c->size, &c->moved, c->limit_ms);
        break;
    case WRITE:
        c->error = stream_write(c->stream, c->memory, c->size, &c->moved, c->limit_ms);
        break;
    case WAIT:
        c->error = stream_wait(c->waits, c->count, c->limit_ms);
        break;
    }
    c->took_us = time_now_us() - start;
    atomic_store(&c->over, true);
}

/* Returns when it is about to sleep. */
static void start_waiting(Call *c)
{
    int before = atomic_load(&sleeps);

    atomic_store(&c->over, false);
    c->thread = thread_create("call", run_call, c, 8192, PRIORITY_NORMAL);
    CHECK(c->thread);
    WAIT_SOON(atomic_load(&sleeps) > before);
    CHECK(atomic_load(&sleeps) > before && !atomic_load(&c->over));
}

static Error finish_call(Call *c)
{
    WAIT_SOON(atomic_load(&c->over));
    CHECK(atomic_load(&c->over));
    if (!atomic_load(&c->over))
        test_end();
    return c->error;
}

/* ---- One thread ---- */

static void test_open(void)
{
    static const struct {
        const char *path;
        Error error;
    } wrong[] = {
        { "/dev/test", ERROR_WRONG_TYPE },       { "/dev/test/database", ERROR_NOT_SUPPORTED }, /* it has no values */
        { "/dev/test/block", ERROR_WRONG_TYPE },
        { "/dev/test/x", ERROR_FILE_NOT_FOUND }, { "x", ERROR_FILE_BAD_NAME },
    };
    Stream *stream;

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        stream = (Stream *)&wrong;
        CHECK(stream_open(wrong[i].path, OPEN_READ, &stream, 0) == wrong[i].error && !stream);
    }
    CHECK(stream_open("/dev/test/bytes", OPEN_END, &stream, 0) == ERROR_BAD_REQUEST);
    CHECK(stream_open("/dev/test/bytes", OPEN_WRITE | OPEN_EMPTY | OPEN_END, &stream, 0) == OK);
    CHECK(stream_close(stream) == OK && atomic_load(&closes) == 1);
}

static void test_bytes(void)
{
    Stream *stream = open_stream("/dev/test/bytes"), *reader;
    char got[4];
    size_t size = 9;

    CHECK(stream_read(stream, got, sizeof got, &size, 0) == ERROR_TIME_LIMIT && size == 0);
    CHECK(writes(stream, "abcdef"));
    CHECK(stream_read(stream, got, sizeof got, &size, FOREVER) == OK && size == 4 &&
          memcmp(got, "abcd", 4) == 0);
    CHECK(stream_read(stream, got, sizeof got, &size, FOREVER) == OK && size == 2);
    CHECK(stream_write(stream, "x", 1, NULL, 0) == OK);
    CHECK(stream_read(stream, got, sizeof got, NULL, 0) == OK && got[0] == 'x');
    CHECK(stream_read(stream, NULL, 1, &size, 0) == ERROR_BAD_REQUEST);
    CHECK(stream_write(stream, NULL, 1, &size, 0) == ERROR_BAD_REQUEST);

    CHECK(stream_open("/dev/test/bytes", OPEN_READ, &reader, 0) == OK);
    CHECK(stream_write(reader, "x", 1, &size, 0) == ERROR_FILE_READ_ONLY && size == 0);
    stream_close(reader);
    stream_close(stream);

    stream = open_stream("/dev/test/deaf");
    CHECK(stream_read(stream, got, sizeof got, &size, FOREVER) == ERROR_NOT_SUPPORTED);
    CHECK(stream_write(stream, "x", 1, &size, FOREVER) == ERROR_NOT_SUPPORTED);
    stream_close(stream);
    stream = open_stream("/dev/test/ended");
    for (int i = 0; i < 2; i++)
        CHECK(stream_read(stream, got, sizeof got, &size, FOREVER) == ERROR_STREAM_END);
    stream_close(stream);
}

static void test_messages(void)
{
    Stream *stream = open_stream("/dev/test/messages");
    char got[MESSAGE_MAX], sender[SENDER_SIZE] = "x";
    size_t size;

    CHECK(writes(stream, "one") && writes(stream, "") && writes(stream, "three"));
    CHECK(stream_read(stream, got, 2, &size, FOREVER) == ERROR_STREAM_MESSAGE_TOO_LONG && size == 3);
    CHECK(stream_read(stream, NULL, 0, &size, 0) == ERROR_STREAM_MESSAGE_TOO_LONG && size == 3);
    CHECK(reads(stream, "one") && reads(stream, ""));
    CHECK(stream_read_from(stream, got, sizeof got, &size, sender, SENDER_SIZE - 1, 0) ==
          ERROR_BAD_REQUEST && size == 0);
    CHECK(stream_read_from(stream, got, sizeof got, &size, sender, sizeof sender, 0) == OK);
    CHECK(size == 5 && strcmp(sender, "10.0.0.5:53") == 0);
    CHECK(writes(stream, "four"));
    CHECK(stream_read_from(stream, got, sizeof got, &size, NULL, 0, 0) == OK && size == 4);
    CHECK(stream_write(stream, got, MESSAGE_MAX + 1, &size, 0) == ERROR_BAD_REQUEST && size == 0);

    for (int i = 0; i < ROOM; i++)
        CHECK(writes(stream, "full"));
    CHECK(stream_write(stream, "more", 4, &size, 20) == ERROR_TIME_LIMIT && size == 0);
    stream_close(stream);

    stream = open_stream("/dev/test/bytes");
    strcpy(sender, "x");
    CHECK(writes(stream, "a"));
    CHECK(stream_read_from(stream, got, 1, NULL, sender, sizeof sender, 0) == OK && !sender[0]);
    stream_close(stream);
    empty_streams();
}

static bool next_is(Stream *stream, uint64_t number)
{
    uint64_t got;

    return stream_read(stream, &got, sizeof got, NULL, 0) == OK && got == number;
}

static void test_everyone(void)
{
    Stream *one = open_stream("/dev/test/everyone"), *other = open_stream("/dev/test/everyone");
    StreamWait wait = { .stream = other, .wanted = WAIT_READ };
    uint64_t number;

    numbers = 0;
    for (int i = 0; i < ROOM; i++)
        add_number();
    for (uint64_t i = 0; i < ROOM; i++)
        CHECK(next_is(one, i));
    CHECK(next_is(other, 0));
    for (int i = 0; i < 3; i++)
        add_number();
    /* other lost the numbers 1 and 2. Asking doesn't take the news. */
    for (int i = 0; i < 2; i++)
        CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_read(other, &number, sizeof number, NULL, 0) == ERROR_STREAM_LOST);
    for (uint64_t i = 3; i < ROOM + 3; i++)
        CHECK(next_is(other, i));
    for (uint64_t i = ROOM; i < ROOM + 3; i++)
        CHECK(next_is(one, i));
    CHECK(stream_read(one, &number, sizeof number, NULL, 0) == ERROR_TIME_LIMIT);
    stream_close(one);
    stream_close(other);
}

/* ---- Waiting ---- */

static void test_limits(void)
{
    Stream *stream = open_stream("/dev/test/bytes");
    char got[ROOM], text[] = "0123456789abcdefghij";
    Call read = MOVE(READ, stream, got, sizeof got, FOREVER);
    size_t size;

    uint64_t start = time_now_us();
    CHECK(stream_read(stream, got, 1, NULL, 50) == ERROR_TIME_LIMIT);
    CHECK(time_now_us() - start >= 50000);

    start_waiting(&read);
    CHECK(writes(stream, "later"));
    CHECK(finish_call(&read) == OK && read.moved == 5 && memcmp(got, "later", 5) == 0);
    read.limit_ms = 60000;
    start_waiting(&read);
    CHECK(writes(stream, "x"));
    CHECK(finish_call(&read) == OK && read.moved == 1 && read.took_us < SOON_US);

    /* What went in before the limit stays in. */
    start = time_now_us();
    CHECK(stream_write(stream, text, 20, &size, 50) == ERROR_TIME_LIMIT && size == ROOM);
    CHECK(time_now_us() - start >= 50000);
    CHECK(stream_write(stream, text, 1, &size, 0) == ERROR_TIME_LIMIT && size == 0);
    CHECK(reads(stream, "01234567"));

    /* Bigger than the room, with a slow reader. */
    Call write = MOVE(WRITE, stream, text, 20, FOREVER);
    char all[20];
    size_t count = 0;
    start_waiting(&write);
    while (count < sizeof all) {
        CHECK(stream_read(stream, all + count, 3 < 20 - count ? 3 : 20 - count, &size, 10000) == OK);
        if (size == 0)
            break;
        count += size;
    }
    CHECK(finish_call(&write) == OK && write.moved == 20 && memcmp(all, text, 20) == 0);
    stream_close(stream);
}

static void test_no_wake_lost(void)
{
    Stream *stream = open_stream("/dev/test/restless");
    char got[1];
    Call call = MOVE(READ, stream, got, 1, FOREVER);

    /* In a thread, so that a lost wake fails instead of hanging. */
    for (int i = 0; i < 1000; i++) {
        atomic_store(&call.over, false);
        CHECK(thread_create("restless", run_call, &call, 8192, PRIORITY_NORMAL));
        if (finish_call(&call) != OK)
            break;
    }
    CHECK(call.error == OK && atomic_load(&restless_reads) == 2000);
    stream_close(stream);
}

static void test_writing_turns(void)
{
    Stream *one = open_stream("/dev/test/bytes"), *other = open_stream("/dev/test/bytes");
    char a[40], b[40], all[80];
    Call first = MOVE(WRITE, one, a, sizeof a, FOREVER), second = MOVE(WRITE, other, b, sizeof b, 30);
    size_t count = 0;

    memset(a, 'a', sizeof a);
    memset(b, 'b', sizeof b);
    start_waiting(&first);
    start_waiting(&second);
    CHECK(finish_call(&second) == ERROR_TIME_LIMIT && second.moved == 0);
    CHECK(second.took_us >= 30000);

    second.limit_ms = FOREVER;
    start_waiting(&second);
    while (count < sizeof all) {
        size_t size;

        CHECK(stream_read(one, all + count, sizeof all - count, &size, 10000) == OK);
        if (size == 0)
            break;
        count += size;
    }
    CHECK(finish_call(&first) == OK && first.moved == 40);
    CHECK(finish_call(&second) == OK && second.moved == 40);
    CHECK(memcmp(all, a, 40) == 0 && memcmp(all + 40, b, 40) == 0);
    stream_close(one);
    stream_close(other);
}

/* One that only asks, as res_wait, and hasn't run since it was refused: who can't wait passes it. */
static void test_asking_turns(void)
{
    bool turn = true; /* somebody has it */
    WaitItem asking = { .asks = true }, reading = { 0 }, later = { 0 };
    Waiter first, now, patient;

    waits_begin(&first, &asking, 1, FOREVER);
    CHECK(!turn_take(&turn, &first, 0));
    turn_end(&turn);
    waits_begin(&now, &reading, 1, 0);
    CHECK(turn_take(&turn, &now, 0));
    turn_end(&turn);
    waits_end(&now);
    waits_begin(&patient, &later, 1, FOREVER); /* one that can wait lets it go first */
    CHECK(!turn_take(&turn, &patient, 0));
    waits_end(&patient);
    waits_end(&first);
}

static atomic_bool busy_stops;
static atomic_int busy_ended;

static void write_always(void *arg)
{
    char text[ROOM * 2] = "";

    while (!atomic_load(&busy_stops))
        CHECK(stream_write(arg, text, sizeof text, NULL, FOREVER) == OK);
    atomic_store(&busy_ended, 1);
}

static bool is_full(void)
{
    lock(&module_lock);
    bool full = bytes.count == ROOM;
    unlock(&module_lock);
    return full;
}

/* A thread that writes all the time doesn't keep the others out. */
static void test_fair(void)
{
    Stream *stream = open_stream("/dev/test/bytes");
    char got[1];
    Call write = MOVE(WRITE, stream, "x", 1, FOREVER);
    int bytes_read = 0;

    CHECK(thread_create("busy", write_always, stream, 8192, PRIORITY_NORMAL));
    WAIT_SOON(is_full());
    start_waiting(&write);
    while (!atomic_load(&write.over) && bytes_read < 20 * ROOM) {
        CHECK(stream_read(stream, got, 1, NULL, 10000) == OK);
        bytes_read++;
        thread_sleep(1);
    }
    CHECK(finish_call(&write) == OK);
    CHECK(bytes_read <= 4 * ROOM);
    atomic_store(&busy_stops, true);
    while (!atomic_load(&busy_ended))
        stream_read(stream, got, 1, NULL, 1);
    stream_close(stream);
    empty_streams();
}

static void test_wait(void)
{
    Stream *bytes_stream = open_stream("/dev/test/bytes"),
           *message_stream = open_stream("/dev/test/messages"),
           *everyone = open_stream("/dev/test/everyone"), *ended = open_stream("/dev/test/ended"),
           *reader;
    StreamWait waits[] = {
        { bytes_stream, WAIT_READ, true }, { message_stream, WAIT_READ, true },
        { everyone, WAIT_READ, true },
    };
    Call call = { .what = WAIT, .waits = waits, .count = 3, .limit_ms = FOREVER };
    uint64_t start = time_now_us();

    CHECK(stream_wait(NULL, 0, 30) == ERROR_TIME_LIMIT && time_now_us() - start >= 30000);
    CHECK(stream_wait(NULL, -1, 0) == ERROR_BAD_REQUEST);

    numbers = 0;
    CHECK(stream_wait(waits, 3, 0) == ERROR_TIME_LIMIT);
    CHECK(!waits[0].ready && !waits[1].ready && !waits[2].ready);
    CHECK(stream_wait(waits, 3, 20) == ERROR_TIME_LIMIT);
    start_waiting(&call);
    CHECK(writes(message_stream, "hello"));
    CHECK(finish_call(&call) == OK && !waits[0].ready && waits[1].ready && !waits[2].ready);
    CHECK(writes(bytes_stream, "abc"));
    CHECK(stream_wait(waits, 3, FOREVER) == OK && waits[0].ready && waits[1].ready);
    CHECK(reads(bytes_stream, "abc") && reads(message_stream, "hello"));
    start_waiting(&call);
    add_number();
    CHECK(finish_call(&call) == OK && !waits[0].ready && !waits[1].ready && waits[2].ready);
    CHECK(next_is(everyone, 0));

    /* For room, while another one is in the middle of its piece: also after it has room. */
    char text[ROOM + 4] = "";
    Call write = MOVE(WRITE, bytes_stream, text, sizeof text, FOREVER);
    StreamWait room = { bytes_stream, WAIT_WRITE, false };
    call.waits = &room;
    call.count = 1;
    CHECK(stream_wait(&room, 1, 0) == OK && room.ready);
    start_waiting(&write);
    start_waiting(&call);
    thread_sleep(20);
    CHECK(!atomic_load(&call.over));
    CHECK(stream_read(bytes_stream, text, ROOM, NULL, 0) == OK);
    CHECK(finish_call(&write) == OK && finish_call(&call) == OK && room.ready);
    CHECK(stream_read(bytes_stream, text, ROOM, NULL, 0) == OK);

    /* What would be an error is ready. */
    CHECK(stream_open("/dev/test/bytes", OPEN_READ, &reader, 0) == OK);
    StreamWait errors[] = { { ended, WAIT_READ, false }, { ended, WAIT_WRITE, false },
                            { reader, WAIT_WRITE, false }, { reader, WAIT_READ, true } };
    CHECK(stream_wait(errors, 4, FOREVER) == OK);
    CHECK(errors[0].ready && errors[1].ready && errors[2].ready && !errors[3].ready);

    stream_close(reader);
    stream_close(bytes_stream);
    stream_close(message_stream);
    stream_close(everyone);
    stream_close(ended);
    empty_streams();
}

/* ---- Ending while somebody waits ---- */

/* A read, a write in the middle of its piece, a write that waits for its turn, and a stream_wait. */
typedef struct {
    Stream *messages, *bytes, *waiting;
    char got[MESSAGE_MAX], text[ROOM + 4];
    StreamWait wait;
    Call read, write, turn, wait_call;
} Waiting;

static void start_all(Waiting *w)
{
    *w = (Waiting){ 0 };
    w->messages = open_stream("/dev/test/messages");
    w->bytes = open_stream("/dev/test/bytes");
    w->waiting = open_stream("/dev/test/messages");
    w->wait = (StreamWait){ w->waiting, WAIT_READ, false };
    w->read = (Call)MOVE(READ, w->messages, w->got, sizeof w->got, FOREVER);
    w->write = (Call)MOVE(WRITE, w->bytes, w->text, sizeof w->text, FOREVER);
    w->turn = (Call)MOVE(WRITE, w->bytes, w->text, 1, FOREVER);
    w->wait_call = (Call){ .what = WAIT, .waits = &w->wait, .count = 1, .limit_ms = FOREVER };
    start_waiting(&w->read);
    start_waiting(&w->write);
    start_waiting(&w->turn);
    start_waiting(&w->wait_call);
}

static void check_gone(Waiting *w)
{
    CHECK(finish_call(&w->read) == ERROR_GONE && w->read.moved == 0);
    CHECK(finish_call(&w->write) == ERROR_GONE && w->write.moved == ROOM);
    CHECK(finish_call(&w->turn) == ERROR_GONE && w->turn.moved == 0);
}

static void test_removed(Place *place)
{
    static Waiting w;

    start_all(&w);
    resolver_remove(place);
    check_gone(&w);
    CHECK(finish_call(&w.wait_call) == OK && w.wait.ready); /* its read then says why */
    CHECK(stream_read(w.waiting, w.got, 1, NULL, FOREVER) == ERROR_GONE);
    CHECK(stream_write(w.bytes, "x", 1, NULL, FOREVER) == ERROR_GONE);
    stream_close(w.messages);
    stream_close(w.bytes);
    stream_close(w.waiting);
    empty_streams();
}

static void test_closed(void)
{
    static Waiting w;
    int before = atomic_load(&closes);

    start_all(&w);
    stream_close(w.messages);
    CHECK(!atomic_load(&w.wait_call.over)); /* another stream of the same resource */
    stream_close(w.bytes);
    stream_close(w.waiting);
    check_gone(&w);
    CHECK(finish_call(&w.wait_call) == ERROR_GONE);
    CHECK(atomic_load(&closes) == before + 2);
    empty_streams();
}

static void stop(Call *c)
{
    atomic_store(&stopped_thread, c->thread);
    thread_wake(c->thread); /* it doesn't end before it sees that */
    CHECK(finish_call(c) == ERROR_STOPPED);
    atomic_store(&stopped_thread, NULL);
}

static void test_stopped(void)
{
    static Waiting w;

    start_all(&w);
    stop(&w.read);
    stop(&w.wait_call);
    stop(&w.write);
    CHECK(w.write.moved == ROOM);
    CHECK(stream_read(w.bytes, w.text, ROOM, NULL, 0) == OK);
    CHECK(finish_call(&w.turn) == OK); /* its turn came */
    CHECK(writes(w.messages, "free") && reads(w.messages, "free"));
    stream_close(w.messages);
    stream_close(w.bytes);
    stream_close(w.waiting);
    empty_streams();
}

/* ---- Many threads ---- */

#define PAIRS 4
#define MESSAGES 10000

static atomic_int arrived, ended_threads;
static atomic_uchar times[MESSAGES]; /* that each one arrived */

static void write_many(void *arg)
{
    Stream *stream = open_stream("/dev/test/messages");

    for (int i = (int)(intptr_t)arg; i < MESSAGES; i += PAIRS)
        CHECK(stream_write(stream, &i, sizeof i, NULL, FOREVER) == OK);
    stream_close(stream);
    atomic_fetch_add(&ended_threads, 1);
}

static void read_many(void *arg)
{
    Stream *stream = arg;
    int number;

    while (atomic_load(&arrived) < MESSAGES) {
        size_t size;
        Error e = stream_read(stream, &number, sizeof number, &size, 50);

        CHECK(e == ERROR_TIME_LIMIT || (e == OK && size == sizeof number));
        if (e != OK)
            continue;
        CHECK(number >= 0 && number < MESSAGES && atomic_fetch_add(&times[number], 1) == 0);
        atomic_fetch_add(&arrived, 1);
    }
    atomic_fetch_add(&ended_threads, 1);
}

static void test_many(void)
{
    Stream *shared = open_stream("/dev/test/messages");
    uint64_t start = time_now_us();
    char text[80];

    for (intptr_t i = 0; i < PAIRS; i++) {
        CHECK(thread_create("writer", write_many, (void *)i, 16384, PRIORITY_NORMAL));
        CHECK(thread_create("reader", read_many, shared, 8192, PRIORITY_NORMAL));
    }
    WAIT_SOON(atomic_load(&ended_threads) == 2 * PAIRS);
    CHECK(atomic_load(&ended_threads) == 2 * PAIRS && atomic_load(&arrived) == MESSAGES);
    snprintf(text, sizeof text, "%d messages in %u us\n", MESSAGES,
             (unsigned)(time_now_us() - start));
    test_print(text);
    stream_close(shared);
}

/* ---- The action read ---- */

static bool answers(const char *path, Error expected, const char *text)
{
    Part *part = part_find("resolver");
    char answer[24];
    Error e = part_action_run(part, part_action_find(part, "read"), &path, 1, answer,
                              sizeof answer);

    if (e == expected && strcmp(answer, text) == 0)
        return true;
    test_print(answer);
    return false;
}

static void test_action(void)
{
    Stream *stream = open_stream("/dev/test/messages");

    CHECK(answers("/dev/test/messages", OK, "nothing now"));
    CHECK(writes(stream, "a\x1b[ é\n\xff") && writes(stream, "") && writes(stream, "\1\2\3\4\5\6"));
    CHECK(writes(stream, "12345678901234567890123") && writes(stream, "1234567890123456789\1"));
    CHECK(writes(stream, "a message that is too long"));
    CHECK(answers("/dev/test/messages", OK, "a\\x1b[ é\\x0a\\xff"));
    CHECK(answers("/dev/test/messages", OK, "an empty message"));
    CHECK(answers("/dev/test/messages", OK, "\\x01\\x02\\x03\\x04\\x05..."));
    CHECK(answers("/dev/test/messages", OK, "12345678901234567890123"));
    CHECK(answers("/dev/test/messages", OK, "1234567890123456789\\x01"));
    CHECK(answers("/dev/test/messages", ERROR_STREAM_MESSAGE_TOO_LONG, "it has 26 bytes"));
    CHECK(answers("/dev/test/database", ERROR_NOT_SUPPORTED, ""));
    CHECK(answers("/dev/test/ended", ERROR_STREAM_END, ""));
    stream_close(stream);
    empty_streams();
}

static void test_leaks(void)
{
    static Waiting w;
    size_t before = mem_free_size();

    for (int i = 0; i < 20; i++) {
        Place *place = resolver_add("test", open_test, NULL);

        start_all(&w);
        if (i % 2)
            resolver_remove(place);
        stream_close(w.messages);
        stream_close(w.bytes);
        stream_close(w.waiting);
        check_gone(&w);
        finish_call(&w.wait_call);
        if (i % 2 == 0)
            resolver_remove(place);
        empty_streams();
    }
    WAIT_SOON(mem_free_size() + 1024 > before); /* the threads' stacks */
    CHECK(mem_free_size() + 1024 > before);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    empty_streams();
    resolver_init();
    Place *place = resolver_add("test", open_test, NULL);
    waits_set_stopped(is_stopped);
    test_open();
    test_bytes();
    test_messages();
    test_everyone();
    test_limits();
    test_no_wake_lost();
    test_writing_turns();
    test_fair();
    test_asking_turns();
    test_wait();
    test_closed();
    test_stopped();
    test_action();
    test_many();
    test_removed(place);
    test_leaks();
    waits_set_stopped(NULL);
    test_end();
}
