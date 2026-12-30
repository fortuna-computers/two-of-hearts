/* The module pc-link, whose PC is this program too: a thread of the kernel, over the socket.
 * With PC_LINK_FOLDER it is only a PC, and restarts the emulator that has that folder
 * (test/pc/emulator.sh). With TEST_CASE=computer it is only a computer, whose part "fake" can crash
 * (test/pc/pc-link.py). */
#include <errno.h>
#include <poll.h>
#include <stdlib.h>

#include "block.h"
#include "calls.h"
#include "database.h"
#include "driver.h"
#include "fs.h"
#include "introspection.h"
#include "kernel.h"
#include "kshell.h"
#include "link-user.h"
#include "log.h"
#include "pc-link/connection.h"
#include "pc-link/pc-link.h"
#include "memory-stream.h"
#include "pc-link/requests.h"
#include "pc-link/signatures.h"
#include "pc-link/values.h"
#include "pc.h"
#include "platform_limits.h"
#include "process.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "rom.h"
#include "resolver.h"
#include "stream.h"
#include "wait.h"

/* ---- The PC ---- */

static int fd;
static bool line_closed; /* by the other side */
static Connection connection;
static uint32_t last_number; /* of a request */

static char text[4 * 1024 * 1024]; /* what came outside the packets */
static size_t text_size;

/* The answers, in the order they came. */
typedef struct {
    size_t size;
    AnswerStart start;
    _Alignas(8) uint8_t data[PACKET_DATA_MAX - sizeof(AnswerStart)];
} Answer;
static Answer answers[2048];
static size_t answers_count;

static void take_text(void *context, const char *more, size_t size)
{
    (void)context;
    if (size > sizeof text - 1 - text_size)
        size = sizeof text - 1 - text_size;
    memcpy(text + text_size, more, size);
    text_size += size;
    text[text_size] = '\0';
}

static void take_answers(void)
{
    const void *message;
    size_t size;

    while (connection_message(&connection, &message, &size)) {
        Answer *a = &answers[answers_count % 2048];

        CHECK(answers_count < 2048);
        CHECK(size >= sizeof a->start && size <= sizeof a->start + sizeof a->data);
        a->size = size - sizeof a->start;
        memcpy(&a->start, message, sizeof a->start);
        memcpy(a->data, (const char *)message + sizeof a->start, a->size);
        answers_count++;
        connection_taken(&connection);
    }
}

/* One turn of the PC's loop, of at most some milliseconds. */
static void step(void)
{
    char bytes[65536];
    const void *packet;
    size_t size;
    struct pollfd input = { .fd = fd, .events = POLLIN };
    uint32_t wait_ms = connection_wait_ms(&connection, time_now_us());

    poll(&input, 1, wait_ms < 5 ? (int)wait_ms : 5);
    ssize_t n = recv(fd, bytes, sizeof bytes, MSG_DONTWAIT);
    if (n == 0 || (n < 0 && errno == ECONNRESET))
        line_closed = true;
    connection_received(&connection, bytes, n > 0 ? (size_t)n : 0, time_now_us());
    take_answers();
    while ((size = connection_next(&connection, &packet, time_now_us())) > 0)
        send(fd, packet, size, MSG_NOSIGNAL);
}

/* Ends the test if it doesn't come true: what follows would only wait for nothing too. */
#define STEP_UNTIL(condition)                                                           \
    do {                                                                                \
        uint64_t start_us = time_now_us();                                              \
        bool reached;                                                                   \
        while (!(reached = (condition)) && time_now_us() - start_us < SOON_US)          \
            step();                                                                     \
        test_check(reached, __FILE__, __LINE__, #condition);                            \
        if (!reached)                                                                   \
            test_end();                                                                 \
    } while (0)

static void step_for(unsigned ms)
{
    uint64_t start_us = time_now_us();

    while (time_now_us() - start_us < ms * 1000ull)
        step();
}

static void connect_pc(const char *folder)
{
    static uint32_t last_id = 1000;

    fd = connect_to(folder);
    line_closed = false;
    connection_init(&connection, CONNECTION_PC, take_text, NULL);
    text_size = answers_count = 0;
    connection_open(&connection, ++last_id, time_now_us());
    STEP_UNTIL(connection.state != CONNECTION_OPENING || line_closed);
}

static void say_goodbye(void)
{
    connection_close(&connection);
    step();
    close(fd);
}

/* Sends a request to this call, and returns its number. */
static uint32_t ask_call(uint32_t call, uint32_t version, uint32_t operation,
                         const IntrospectionRequest *request, size_t size)
{
    const uint32_t start[] = { ++last_number, call, version, operation };
    uint8_t message[sizeof start + sizeof *request];

    memcpy(message, start, sizeof start);
    memcpy(message + sizeof start, request, size);
    STEP_UNTIL(connection_send(&connection, message, sizeof start + size));
    return last_number;
}

static uint32_t ask(uint32_t operation, const IntrospectionRequest *request)
{
    return ask_call(CALL_INTROSPECT, INTROSPECTION_VERSION, operation, request, sizeof *request);
}

/* NULL if it hasn't come. */
static const Answer *find_answer(uint32_t number)
{
    for (size_t i = 0; i < answers_count; i++)
        if (answers[i].start.number == number)
            return &answers[i];
    return NULL;
}

static const Answer *wait_answer(uint32_t number)
{
    const Answer *answer;

    STEP_UNTIL((answer = find_answer(number)) != NULL);
    return answer;
}

static IntrospectionRequest request_for(const char *part, const char *name)
{
    IntrospectionRequest request = { 0 };

    strcpy(request.part, part);
    strcpy(request.name, name);
    return request;
}

static uint32_t ask_run(const char *part, const char *action)
{
    IntrospectionRequest request = request_for(part, action);

    return ask(INTROSPECTION_RUN, &request);
}

static uint32_t ask_part(const char *part)
{
    IntrospectionRequest request = request_for(part, "");

    return ask(INTROSPECTION_PART, &request);
}

/* ---- Calls for resources ---- */

static const Signature *signature_of(uint32_t call)
{
    const Signature *s = signatures;

    while (s->call != call)
        s++;
    return s;
}

/* A request with these bytes as its arguments. */
static uint32_t ask_raw(uint32_t call, const void *arguments, size_t size)
{
    static uint8_t message[PACKET_DATA_MAX];
    RequestStart start = { ++last_number, call };

    CHECK(sizeof start + size <= sizeof message);
    memcpy(message, &start, sizeof start);
    if (size > 0)
        memcpy(message + sizeof start, arguments, size);
    STEP_UNTIL(connection_send(&connection, message, sizeof start + size));
    return start.number;
}

static uint32_t ask_resource(uint32_t call, const LinkValue *arguments)
{
    static uint8_t bytes[PACKET_DATA_MAX];
    size_t size = values_write(signature_of(call)->arguments, arguments, bytes, sizeof bytes);

    CHECK(size > 0);
    return ask_raw(call, bytes, size);
}

static LinkValue results[SIGNATURE_MAX]; /* of the last answer that was looked at */

/* The error, once it comes. The results must all be there. */
static Error resource_answer(uint32_t number, uint32_t call)
{
    static _Alignas(8) char memory[PACKET_DATA_MAX];
    const Answer *answer = wait_answer(number);
    const char *letters = signature_of(call)->results;
    size_t needed;

    CHECK(values_check(letters, answer->data, answer->size, &needed) && needed <= sizeof memory);
    memset(results, 0, sizeof results);
    values_read(letters, answer->data, answer->size, memory, results);
    return (Error)answer->start.error;
}

/* CALL(CALL_STREAM_CLOSE, { handle }): the error. */
#define CALL(call, ...) \
    resource_answer(ask_resource(call, (LinkValue[]){ __VA_ARGS__ }), call)

static int64_t open_link_stream(const char *path, unsigned how)
{
    CHECK(CALL(CALL_STREAM_OPEN, { .text = path }, { how }, { 0 }) == OK && results[0].number != 0);
    return results[0].number;
}

static bool data_is(const char *data)
{
    return results[0].data.size == strlen(data) && memcmp(results[0].data.at, data, strlen(data)) == 0;
}

/* A value of pc-link, read here and not over the link. */
static int link_value(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("pc-link"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return value.row->type == VALUE_BOOL ? data.boolean : (int)data.unsigned_number;
}

/* All were answered, or forgotten, so none has memory. */
static void check_all_freed(size_t free_before)
{
    STEP_UNTIL(link_value("requests") == 0);
    CHECK(mem_free_size() == free_before);
}

static bool logged(const char *line)
{
    static char log[64 * 1024 + 1];

    log[log_read(log, sizeof log - 1)] = '\0';
    return strstr(log, line) != NULL;
}

/* ---- A part whose actions wait for the test ---- */

static atomic_int waiting; /* actions that have begun and not ended */
static atomic_int let_go;  /* how many more of them may end */

static Error run_wait(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    int left;

    (void)part;
    (void)arguments;
    atomic_fetch_add(&waiting, 1);
    do {
        thread_sleep(1);
        left = atomic_load(&let_go);
    } while (left == 0 || !atomic_compare_exchange_strong(&let_go, &left, left - 1));
    atomic_fetch_sub(&waiting, 1);
    snprintf(answer, size, "waited");
    return OK;
}

/* Longer than kshell waits before it asks what to do. */
static Error run_doze(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    thread_sleep(6000);
    snprintf(answer, size, "dozed");
    return OK;
}

static Error run_crash(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    kernel_crash("reason %d", 42);
}

static const Action fake_actions[] = {
    { "wait", .run = run_wait },
    { "doze", .run = run_doze },
    { "crash", .run = run_crash },
    { 0 },
};
static Part fake = { .name = "fake", .actions = fake_actions };

/* The database /dev/fake: volume = 70. */
static Error list_fake(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    return *inside ? ERROR_NOT_FOUND : names_add(names, "volume", NULL);
}

static Error get_fake(Resource *resource, const char *key, DbValue *value)
{
    (void)resource;
    if (strcmp(key, "volume") != 0)
        return ERROR_NOT_FOUND;
    *value = (DbValue){ .type = DB_INT, .integer = 70 };
    return OK;
}

static Error open_fake(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource database = { .type = RESOURCE_DATABASE, .list = list_fake, .get = get_fake };

    (void)instance;
    (void)how;
    *resource = &database;
    return *inside ? ERROR_FILE_NOT_FOUND : OK;
}

/* /dev/streams: "bytes", "messages" and "pipe" are in memory, and a read of "stuck" waits for let_go, whatever
 * happens to its handle. */
#define QUEUE 64
static Resource *bytes_stream, *messages_stream, *pipe_stream;

static Error read_stuck(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got, char *sender)
{
    char answer[8];

    (void)resource, (void)position, (void)to, (void)size, (void)sender;
    *got = 0;
    run_wait(NULL, NULL, answer, sizeof answer);
    return ERROR_STREAM_END;
}

static Error open_streams(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource stuck = { .type = RESOURCE_STREAM, .read = read_stuck };

    (void)instance, (void)how;
    *resource = strcmp(inside, "bytes") == 0 ? bytes_stream
                : strcmp(inside, "messages") == 0 ? messages_stream
                : strcmp(inside, "pipe") == 0 ? pipe_stream
                : strcmp(inside, "stuck") == 0 ? &stuck : NULL;
    if (*resource && *resource != &stuck)
        memory_stream_use(*resource);
    return *resource ? OK : ERROR_FILE_NOT_FOUND;
}

/* One more of pc-link itself, as the tests of the test build will be. */
static Error run_hello(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    snprintf(answer, size, "hello");
    return OK;
}

static const Action more_actions[] = { { "hello", .run = run_hello }, { 0 } };

/* ---- The tests ---- */

/* The answer over the link must be what the call gives here. */
static Error compare(uint32_t operation, const IntrospectionRequest *request, bool changes)
{
    static _Alignas(8) uint8_t direct[sizeof(IntrospectionAction)];
    size_t size = introspect_answer_size(operation);
    const Answer *answer = wait_answer(ask(operation, request));
    Error e = introspect(INTROSPECTION_VERSION, operation, request, sizeof *request, direct, size);

    CHECK(answer->start.error == e && answer->size == size);
    if (!changes && memcmp(answer->data, direct, size) != 0) {
        CHECK(!"the same answer");
        test_print(request->part);
        test_print("\n");
    }
    answers_count = 0;
    return e;
}

static void test_everything(void)
{
    IntrospectionRequest part_request = { 0 };

    for (Part *part = part_next(NULL); part; part = part_next(part), part_request.number++) {
        bool is_link = strcmp(part->name, "pc-link") == 0; /* its values change with each request */
        IntrospectionRequest request = request_for(part->name, "");

        CHECK(compare(INTROSPECTION_PART, &part_request, false) == OK);
        while (compare(INTROSPECTION_VALUE, &request, is_link) == OK)
            request.number++;
        CHECK(request.number > 0);
        request.number = 0;
        while (compare(INTROSPECTION_ACTION, &request, false) == OK)
            request.number++;
        CHECK(!part->is_driver || request.number > 0);
    }
    CHECK(part_request.number > 5);
    CHECK(compare(INTROSPECTION_PART, &part_request, false) == ERROR_NOT_FOUND);
}

static void test_changes(void)
{
    IntrospectionRequest request = request_for("sound", "volume");

    request.texts_count = 1;
    strcpy(request.texts[0], "40");
    const Answer *answer = wait_answer(ask(INTROSPECTION_CHANGE, &request));
    CHECK(answer->start.error == OK && strcmp((const char *)answer->data, "40") == 0);
    strcpy(request.texts[0], "400");
    answer = wait_answer(ask(INTROSPECTION_CHANGE, &request));
    CHECK(answer->start.error == ERROR_BAD_REQUEST);
    CHECK(strstr((const char *)answer->data, "must be a number from 0 to 100"));

    answer = wait_answer(ask_run("sound", "restart"));
    CHECK(answer->start.error == OK && answer->size == sizeof(IntrospectionText));
    answer = wait_answer(ask_part("sound"));
    CHECK(((const IntrospectionPart *)answer->data)->restarts == 1);

    answer = wait_answer(ask_run("pc-link", "hello"));
    CHECK(answer->start.error == OK && strcmp((const char *)answer->data, "hello") == 0);
}

static void test_wrong_requests(void)
{
    IntrospectionRequest request = request_for("sound", "");
    const Answer *answer;

    answer = wait_answer(ask_call(CALL_INTROSPECT, INTROSPECTION_VERSION + 1, INTROSPECTION_PART,
                                  &request, sizeof request));
    CHECK(answer->start.error == ERROR_OTHER_VERSION && answer->size == 0);
    answer = wait_answer(ask(99, &request));
    CHECK(answer->start.error == ERROR_BAD_REQUEST && answer->size == 0);
    answer = wait_answer(ask_call(CALL_LOG, 0, 0, &request, 0));
    CHECK(answer->start.error == ERROR_NOT_SUPPORTED && answer->size == 0);
    answer = wait_answer(ask_call(99, 0, 0, &request, sizeof request));
    CHECK(answer->start.error == ERROR_NOT_SUPPORTED && answer->size == 0);

    /* Only up to the last text used. */
    answer = wait_answer(ask_call(CALL_INTROSPECT, INTROSPECTION_VERSION, INTROSPECTION_PART,
                                  &request, offsetof(IntrospectionRequest, texts)));
    CHECK(answer->start.error == OK && answer->size == sizeof(IntrospectionPart));
    /* The largest message. */
    static uint8_t large[PACKET_DATA_MAX];
    const uint32_t start[] = { ++last_number, CALL_INTROSPECT, INTROSPECTION_VERSION,
                               INTROSPECTION_PART };
    memcpy(large, start, sizeof start);
    CHECK(connection_send(&connection, large, sizeof large));
    answer = wait_answer(start[0]);
    CHECK(answer->start.error == ERROR_BAD_REQUEST);
    answer = wait_answer(ask_raw(CALL_INTROSPECT, large + 8, 7)); /* half of its beginning */
    CHECK(answer->start.error == ERROR_BAD_REQUEST && answer->size == 0);

    size_t before = answers_count;
    CHECK(connection_send(&connection, large, sizeof(RequestStart) - 1));
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    CHECK(answers_count == before + 1);
    CHECK(logged("pc-link: ERROR: a request of 7 bytes is too short\n"));
}

/* The one of doc/internals/pc-link.md, "Requests". */
static void test_documented_example(void)
{
    static const uint8_t request[] = {
        0x07, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
        0x00, 0x73, 0x6f, 0x75, 0x6e, 0x64, 0x00,
    };

    answers_count = 0;
    CHECK(connection_send(&connection, request, sizeof request));
    const Answer *answer = wait_answer(7);
    CHECK(answer->start.error == OK && answer->size == 336);
    CHECK(memcmp(answer->data, "sound\0", 7) == 0);
}

static void test_many_at_once(void)
{
    size_t free_before = mem_free_size();
    uint32_t slow = ask_run("fake", "wait");

    answers_count = 0;
    for (int i = 1; i < REQUESTS_MAX; i++)
        ask_part("sound");
    STEP_UNTIL(answers_count == REQUESTS_MAX - 1);
    CHECK(!find_answer(slow));
    atomic_store(&let_go, 1);
    const Answer *answer = wait_answer(slow);
    CHECK(answer->start.error == OK && strcmp((const char *)answer->data, "waited") == 0);
    check_all_freed(free_before);
}

/* A request has its memory from when it arrives, for its answer too. Others that find none are
 * refused, and the connection goes on. */
static void test_memory_full(void)
{
    size_t free_before = mem_free_size();

    uint32_t slow = ask_run("fake", "wait");
    STEP_UNTIL(atomic_load(&waiting) == 1);
    STEP_UNTIL(link_value("requests") == 1);
    size_t taken = free_before - mem_free_size();
    CHECK(taken > 8 * 1024 && taken < 9 * 1024);

    void *rest = mem_alloc(mem_free_size() - 4 * 1024);
    CHECK(rest);
    const Answer *answer = wait_answer(ask_part("sound"));
    CHECK(answer->start.error == ERROR_NO_MEMORY && answer->size == 0);
    atomic_store(&let_go, 1);
    answer = wait_answer(slow);
    CHECK(answer->start.error == OK && answer->size == sizeof(IntrospectionText));
    CHECK(strcmp((const char *)answer->data, "waited") == 0);
    STEP_UNTIL(link_value("requests") == 0);
    mem_free(rest);

    rest = mem_alloc(mem_free_size() - 4 * 1024); /* now with no request open */
    CHECK(rest);
    CHECK(wait_answer(ask_part("sound"))->start.error == ERROR_NO_MEMORY);
    CHECK(connection.state == CONNECTION_OPEN);
    mem_free(rest);
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    check_all_freed(free_before);
}

/* All the threads busy, for longer than the silence that ends a connection. They are created when needed. */
static void test_all_places_taken(void)
{
    answers_count = 0;
    CHECK(link_value("threads") == PC_LINK_WORK_THREADS);
    for (int i = 0; i < REQUESTS_MAX; i++)
        ask_run("fake", "wait");
    STEP_UNTIL(atomic_load(&waiting) == REQUESTS_MAX);
    uint32_t too_many = ask_part("sound");
    const Answer *answer = wait_answer(too_many);
    CHECK(answer->start.error == ERROR_BAD_REQUEST && answer->size == 0);
    CHECK(link_value("requests") == REQUESTS_MAX && link_value("threads") == PC_LINK_WORK_THREADS_MAX);

    step_for(6000);
    CHECK(connection.state == CONNECTION_OPEN);
    CHECK(answers_count == 1);
    atomic_store(&let_go, 1);
    STEP_UNTIL(link_value("requests") == REQUESTS_MAX - 1);
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    atomic_store(&let_go, REQUESTS_MAX - 1);
    STEP_UNTIL(answers_count == REQUESTS_MAX + 2);
    STEP_UNTIL(link_value("requests") == 0);
    CHECK(link_value("threads") == PC_LINK_WORK_THREADS_MAX);
}

/* ---- Resources ---- */

/* As another program would. */
static void write_here(const char *path, const char *text_to_write)
{
    Stream *stream;

    CHECK(stream_open(path, OPEN_WRITE, &stream, 0) == OK);
    CHECK(stream_write(stream, text_to_write, strlen(text_to_write), NULL, 0) == OK);
    CHECK(stream_close(stream) == OK);
}

static void test_files(void)
{
    static char large[PC_DATA_MAX], text_there[PC_DATA_MAX];
    const unsigned all = OPEN_READ | OPEN_WRITE | OPEN_CREATE;

    int64_t s = open_link_stream("/tmp/link \xc3\xa9", all);
    CHECK(CALL(CALL_STREAM_WRITE, { s }, { .data = { "hello", 5 } }, { 0 }) == OK && results[0].number == 5);
    CHECK(CALL(CALL_STREAM_MOVE, { s }, { -4 }, { FROM_HERE }) == OK && results[0].number == 1);
    CHECK(CALL(CALL_STREAM_READ, { s }, { 3 }, { 0 }) == OK && data_is("ell"));
    CHECK(CALL(CALL_STREAM_READ_FROM, { s }, { INT64_MAX }, { 0 }) == OK && data_is("o"));
    CHECK(results[1].number == 1 && strcmp(results[2].text, "") == 0);
    CHECK(CALL(CALL_STREAM_READ, { s }, { 3 }, { 0 }) == ERROR_STREAM_END && data_is(""));

    CHECK(CALL(CALL_BLOCK_OPEN, { .text = "/tmp/link \xc3\xa9" }, { OPEN_READ | OPEN_WRITE }) == OK);
    int64_t b = results[0].number;
    CHECK(CALL(CALL_BLOCK_WRITE, { b }, { 4 }, { .data = { "y\0!", 3 } }) == OK && results[0].number == 3);
    CHECK(CALL(CALL_BLOCK_WRITE, { b }, { (int64_t)AT_END }, { .data = { "z", 1 } }) == OK);
    CHECK(CALL(CALL_BLOCK_SIZE, { b }) == OK && results[0].number == 8);
    CHECK(CALL(CALL_BLOCK_READ, { b }, { 3 }, { 100 }) == OK && results[0].data.size == 5 &&
          memcmp(results[0].data.at, "ly\0!z", 5) == 0);
    CHECK(CALL(CALL_BLOCK_RESIZE, { b }, { 2 }) == OK);
    CHECK(CALL(CALL_BLOCK_READ, { b }, { 0 }, { 100 }) == OK && data_is("he"));

    /* The largest piece, and what is over it. */
    for (size_t i = 0; i < sizeof large; i++)
        large[i] = (char)(i * 7 + i / 256);
    CHECK(CALL(CALL_BLOCK_WRITE, { b }, { 1 }, { .data = { large, sizeof large } }) == OK &&
          results[0].number == PC_DATA_MAX);
    CHECK(CALL(CALL_BLOCK_READ, { b }, { 1 }, { PC_DATA_MAX + 1 }) == OK &&
          results[0].data.size == PC_DATA_MAX && memcmp(results[0].data.at, large, sizeof large) == 0);
    CHECK(CALL(CALL_STREAM_MOVE, { s }, { 1 }, { FROM_START }) == OK);
    CHECK(CALL(CALL_STREAM_READ_FROM, { s }, { PC_DATA_MAX }, { 0 }) == OK &&
          results[1].number == PC_DATA_MAX && memcmp(results[0].data.at, large, sizeof large) == 0 &&
          results[2].text[0] == '\0');

    /* The same file is there for the others. */
    Block *here;
    size_t got;
    CHECK(block_open("/tmp/link \xc3\xa9", OPEN_READ, &here) == OK);
    CHECK(block_read(here, 1, text_there, sizeof text_there, &got) == OK && got == sizeof text_there &&
          memcmp(text_there, large, sizeof large) == 0 && block_close(here) == OK);

    CHECK(CALL(CALL_BLOCK_CLOSE, { s }) == ERROR_BAD_REQUEST); /* another type */
    CHECK(CALL(CALL_BLOCK_CLOSE, { b }) == OK && CALL(CALL_STREAM_CLOSE, { s }) == OK);
    CHECK(CALL(CALL_BLOCK_CLOSE, { b }) == ERROR_BAD_REQUEST);
    CHECK(CALL(CALL_BLOCK_SIZE, { b }) == ERROR_BAD_REQUEST && results[0].number == 0);
}

/* The call was made, so all its results are there. */
static void test_results_with_errors(void)
{
    static const char many[100];

    CHECK(CALL(CALL_STREAM_OPEN, { .text = "/tmp/none" }, { OPEN_READ }, { 0 }) == ERROR_FILE_NOT_FOUND &&
          results[0].number == 0);
    CHECK(CALL(CALL_BLOCK_OPEN, { .text = "/tmp/none" }, { OPEN_READ }) == ERROR_FILE_NOT_FOUND);

    int64_t s = open_link_stream("/dev/streams/messages", OPEN_READ | OPEN_WRITE);
    CHECK(CALL(CALL_STREAM_READ_FROM, { s }, { 10 }, { 1 }) == ERROR_TIME_LIMIT && data_is(""));
    CHECK(CALL(CALL_STREAM_WRITE, { s }, { .data = { "a message", 9 } }, { 0 }) == OK);
    CHECK(CALL(CALL_STREAM_READ_FROM, { s }, { 5 }, { 0 }) == ERROR_STREAM_MESSAGE_TOO_LONG);
    CHECK(data_is("") && results[1].number == 9);
    CHECK(CALL(CALL_STREAM_READ, { s }, { 5 }, { 0 }) == ERROR_STREAM_MESSAGE_TOO_LONG && data_is(""));
    CHECK(CALL(CALL_STREAM_READ_FROM, { s }, { 9 }, { 0 }) == OK && data_is("a message"));
    char *end;
    CHECK(results[1].number == 9 && strtol(results[2].text, &end, 10) > 0 && !*end); /* its number in /proc */
    CHECK(CALL(CALL_STREAM_CLOSE, { s }) == OK);

    s = open_link_stream("/dev/streams/bytes", OPEN_READ | OPEN_WRITE);
    CHECK(CALL(CALL_STREAM_WRITE, { s }, { .data = { many, sizeof many } }, { 1 }) == ERROR_TIME_LIMIT &&
          results[0].number == QUEUE);
    CHECK(CALL(CALL_STREAM_MOVE, { s }, { 0 }, { FROM_START }) == ERROR_NOT_SUPPORTED);
    CHECK(CALL(CALL_STREAM_READ, { s }, { QUEUE }, { 0 }) == OK && results[0].data.size == QUEUE);
    CHECK(CALL(CALL_STREAM_CLOSE, { s }) == OK);
}

/* Nothing is carried out, and nothing comes after the error. */
static bool refused(uint32_t number, Error e)
{
    const Answer *answer = wait_answer(number);

    return answer->start.error == e && answer->size == 0;
}

static void test_wrong_arguments(void)
{
    static uint8_t bytes[200];
    LinkValue open[] = { { .text = "/tmp/never" }, { OPEN_WRITE | OPEN_CREATE }, { 0 } };
    size_t size = values_write("tnn", open, bytes, sizeof bytes);

    for (size_t cut = 0; cut < size; cut++)
        CHECK(refused(ask_raw(CALL_STREAM_OPEN, bytes, cut), ERROR_BAD_REQUEST));
    CHECK(refused(ask_raw(CALL_STREAM_OPEN, bytes, size + 1), ERROR_BAD_REQUEST));
    bytes[5] = '\0';
    CHECK(refused(ask_raw(CALL_STREAM_OPEN, bytes, size), ERROR_BAD_REQUEST));

    static const int64_t not_32_bits[] = { -1, (int64_t)UINT32_MAX + 1, INT64_MIN };
    for (int i = 0; i < 3; i++) {
        open[2].number = not_32_bits[i];
        CHECK(refused(ask_resource(CALL_STREAM_OPEN, open), ERROR_BAD_REQUEST));
        open[2].number = 0;
        LinkValue how = open[1];
        open[1].number = not_32_bits[i];
        CHECK(refused(ask_resource(CALL_STREAM_OPEN, open), ERROR_BAD_REQUEST));
        open[1] = how;
    }
    CHECK(refused(ask_resource(CALL_BLOCK_READ, (LinkValue[]){ { 1 }, { 0 }, { -1 } }), ERROR_BAD_REQUEST));
    CHECK(CALL(CALL_BLOCK_OPEN, { .text = "/tmp/never" }, { OPEN_READ }) == ERROR_FILE_NOT_FOUND);

    CHECK(CALL(CALL_STREAM_CLOSE, { 0 }) == ERROR_BAD_REQUEST);
    CHECK(CALL(CALL_STREAM_CLOSE, { -1 }) == ERROR_BAD_REQUEST);
    CHECK(refused(ask_raw(CALL_BLOCK_MAP, bytes, 8), ERROR_NOT_SUPPORTED));
    CHECK(refused(ask_raw(CALL_RES_LOCK, NULL, 0), ERROR_NOT_SUPPORTED));
}

/* The one of doc/internals/pc-link.md, "Requests". */
static void test_documented_call(void)
{
    static const uint8_t request[] = {
        0x08, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, '/', 't', 'm', 'p', '/',
        'n', 'o', 'n', 'e', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00,
    };
    static const uint8_t handle[8];

    answers_count = 0;
    CHECK(connection_send(&connection, request, sizeof request));
    const Answer *answer = wait_answer(8);
    CHECK(answer->start.error == 19 && answer->size == 8 && memcmp(answer->data, handle, 8) == 0);
}

/* Reads that wait in all the places, until something comes. */
static void test_many_reads(void)
{
    uint32_t reads[REQUESTS_MAX];
    int64_t s = open_link_stream("/dev/streams/messages", OPEN_READ | OPEN_WRITE);
    const LinkValue read[] = { { s }, { 100 }, { FOREVER } };
    int done = 0;

    answers_count = 0;
    for (int i = 0; i < REQUESTS_MAX; i++)
        reads[i] = ask_resource(CALL_STREAM_READ, read);
    CHECK(refused(ask_resource(CALL_STREAM_READ, read), ERROR_BAD_REQUEST));
    step_for(50);
    CHECK(answers_count == 1);

    write_here("/dev/streams/messages", "one");
    STEP_UNTIL(answers_count == 2);
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    for (int i = 1; i < REQUESTS_MAX; i++)
        CHECK(CALL(CALL_STREAM_WRITE, { s }, { .data = { "one", 3 } }, { FOREVER }) == OK);
    for (int i = 0; i < REQUESTS_MAX; i++)
        done += resource_answer(reads[i], CALL_STREAM_READ) == OK && data_is("one");
    CHECK(done == REQUESTS_MAX);
    CHECK(CALL(CALL_STREAM_CLOSE, { s }) == OK);
}

/* Says goodbye, or a new PC takes its place without a word. */
static void change_pc(bool goodbye)
{
    if (goodbye) {
        say_goodbye();
        connect_pc(folder_path());
    } else {
        text_size = answers_count = 0;
        connection_open(&connection, connection.id + 100000, time_now_us());
        STEP_UNTIL(connection.state != CONNECTION_OPENING);
    }
    CHECK(connection.state == CONNECTION_OPEN);
}

#define ENDS 200

/* The link ends with reads that wait, a write that waits for room, and more that is open. */
static void test_link_ends(void)
{
    size_t free_before = 0;
    char end[8];

    for (int i = 0; i < ENDS; i++) {
        Stream *reader;

        CHECK(stream_open("/dev/streams/pipe", OPEN_READ, &reader, 0) == OK);
        int64_t pipe = open_link_stream("/dev/streams/pipe", OPEN_WRITE);
        int64_t messages = open_link_stream("/dev/streams/messages", OPEN_READ);
        int64_t bytes = open_link_stream("/dev/streams/bytes", OPEN_WRITE);
        CHECK(CALL(CALL_STREAM_WRITE, { bytes }, { .data = { text, QUEUE } }, { 0 }) == OK);
        for (int j = 1; j < REQUESTS_MAX; j++)
            ask_resource(CALL_STREAM_READ, (LinkValue[]){ { messages }, { 10 }, { FOREVER } });
        ask_resource(CALL_STREAM_WRITE, (LinkValue[]){ { bytes }, { .data = { "x", 1 } }, { FOREVER } });
        if (i % 4 < 2) /* or the last ones are only on their way */
            STEP_UNTIL(link_value("requests") == REQUESTS_MAX);
        change_pc(i % 2);

        /* What the new one opens isn't closed with the rest. */
        int64_t file = open_link_stream("/tmp/kept", OPEN_READ | OPEN_WRITE | OPEN_CREATE);
        CHECK(CALL(CALL_STREAM_CLOSE, { pipe }) == ERROR_BAD_REQUEST);
        CHECK(CALL(CALL_STREAM_READ, { messages }, { 10 }, { FOREVER }) == ERROR_BAD_REQUEST);
        CHECK(stream_read(reader, end, sizeof end, NULL, 0) == ERROR_STREAM_END);
        CHECK(stream_close(reader) == OK);
        int64_t drain = open_link_stream("/dev/streams/bytes", OPEN_READ);
        CHECK(CALL(CALL_STREAM_READ, { drain }, { 100 }, { 0 }) == OK && results[0].data.size == QUEUE);
        CHECK(CALL(CALL_STREAM_CLOSE, { drain }) == OK && CALL(CALL_STREAM_CLOSE, { file }) == OK);
        STEP_UNTIL(link_value("requests") == 0);
        if (i == 3) /* the table of handles has grown */
            free_before = mem_free_size();
    }
    check_all_freed(free_before);
    CHECK(link_value("threads") == PC_LINK_WORK_THREADS_MAX);
}

/* A call that nothing can end keeps the next PC's calls for resources waiting, and nothing else. */
static void test_slow_end(void)
{
    int64_t s = open_link_stream("/dev/streams/stuck", OPEN_READ);

    ask_resource(CALL_STREAM_READ, (LinkValue[]){ { s }, { 10 }, { 0 } });
    STEP_UNTIL(atomic_load(&waiting) == 1);
    for (int i = 0; i < 3; i++) { /* those of the first two are forgotten */
        change_pc(i % 2);
        uint32_t open = ask_resource(CALL_BLOCK_OPEN, (LinkValue[]){ { .text = "/tmp/kept" }, { OPEN_READ } });
        CHECK(wait_answer(ask_part("sound"))->start.error == OK);
        step_for(50);
        CHECK(!find_answer(open));
        if (i == 2) {
            atomic_store(&let_go, 1);
            CHECK(resource_answer(open, CALL_BLOCK_OPEN) == OK);
            CHECK(CALL(CALL_BLOCK_CLOSE, { results[0].number }) == OK);
        }
    }
    CHECK(CALL(CALL_STREAM_CLOSE, { s }) == ERROR_BAD_REQUEST);
}

/* ---- Databases, waiting, programs and copies: what ends with the link. The rest: test/kernel/pc-link-calls.c ---- */

#define NUMBERS(...) { .numbers = { (int64_t[]){ __VA_ARGS__ }, sizeof(int64_t[]){ __VA_ARGS__ } / 8 } }
#define TEXTS(...) \
    { .texts = { (const char *const[]){ __VA_ARGS__ }, sizeof(const char *const[]){ __VA_ARGS__ } / sizeof(char *) } }

#define NONE { .texts = { NULL, 0 } } /* {0} would leave the count of a union as it was */

#define PROGRAM "/tmp/signals.prog"
#define BIG_SIZE (8 * 1024 * 1024)
#ifdef __SANITIZE_THREAD__
#define PROGRAM_ENDS 40
#else
#define PROGRAM_ENDS 100
#endif

static bool exists(const char *path)
{
    OpenResource *open;

    if (resolver_open(path, OPEN_READ, &open) != OK)
        return false;
    resolver_close(open);
    return true;
}

static void put_files(void)
{
    size_t size;
    void *file = program_file("signals", &size);
    Block *block;

    CHECK(block_open(PROGRAM, OPEN_WRITE | OPEN_CREATE, &block) == OK);
    CHECK(block_write(block, 0, file, size, NULL) == OK && block_close(block) == OK);
    mem_free(file);
    CHECK(block_open("/tmp/big", OPEN_WRITE | OPEN_CREATE, &block) == OK);
    CHECK(block_resize(block, BIG_SIZE) == OK && block_close(block) == OK);
}

/* A request for signals.c of test/programs. */
static uint32_t ask_program(const char *how, const char *value, bool ends_with_parent)
{
    return ask_resource(CALL_PROCESS_START, (LinkValue[]){ { .text = PROGRAM }, TEXTS("signals", how, value),
                                                           NONE, { 0 }, NONE, NONE, { ends_with_parent } });
}

static int start_program(const char *how, const char *value, bool ends_with_parent)
{
    CHECK(resource_answer(ask_program(how, value, ends_with_parent), CALL_PROCESS_START) == OK &&
          results[0].number > 0);
    return (int)results[0].number;
}

/* False: there is none with this number. */
static bool look_at(int number, ProcessInfo *info)
{
    static ProcessInfo list[200];
    size_t count = processes_list(list, 200);

    for (size_t i = 0; i < count && i < 200; i++)
        if (list[i].number == number) {
            *info = list[i];
            return true;
        }
    return false;
}

static bool is_running(int number)
{
    ProcessInfo info;

    return look_at(number, &info);
}

/* pc-link is one too. */
static size_t programs(void)
{
    return processes_list(NULL, 0) - 1;
}

static int64_t open_signals(void)
{
    static ProcessInfo list[200];
    char path[40];
    size_t count = processes_list(list, 200);

    for (size_t i = 0; i < count; i++)
        if (list[i].module)
            snprintf(path, sizeof path, "/proc/%d/signals", list[i].number);
    return open_link_stream(path, OPEN_READ);
}

/* The PC hears how its programs end, and a wait for that and another stream. */
static void test_program_ends(void)
{
    char message[40];
    int64_t heard = open_signals(), other = open_link_stream("/dev/streams/messages", OPEN_READ);
    LinkValue both[] = { NUMBERS(other, heard), NUMBERS(WAIT_READ, WAIT_READ), { FOREVER } };
    uint32_t wait = ask_resource(CALL_RES_WAIT, both);

    step_for(50);
    CHECK(!find_answer(wait));
    int number = start_program("r", "7", true);
    CHECK(resource_answer(wait, CALL_RES_WAIT) == OK && results[0].numbers.count == 2);
    CHECK(results[0].numbers.at[0] == 0 && results[0].numbers.at[1] == 1);
    snprintf(message, sizeof message, "ended %d 7", number);
    CHECK(CALL(CALL_STREAM_READ, { heard }, { 100 }, { 0 }) == OK && data_is(message));
    CHECK(CALL(CALL_STREAM_CLOSE, { heard }) == OK && CALL(CALL_STREAM_CLOSE, { other }) == OK);
}

static bool is_ready(int number)
{
    char line[40];

    snprintf(line, sizeof line, " signals: ready %d\n", number);
    return logged(line);
}

/* Those with ends_with_parent get "stop", and end by force if they don't answer; the others go on. What wasn't
 * saved is lost. */
static void test_link_ends_with_programs(void)
{
    ProcessInfo info;
    int stays = start_program("z", "0", false), simple = start_program("z", "0", true);
    int ignores = start_program("i", "0", true), saves = start_program("s", "0", true);

    STEP_UNTIL(is_ready(ignores) && is_ready(saves)); /* they have opened their signals */
    CHECK(CALL(CALL_DB_OPEN, { .text = "/tmp/lost.toml" }, { OPEN_WRITE | OPEN_CREATE }, { 0 }) == OK);
    CHECK(CALL(CALL_DB_SET, { results[0].number }, { .text = "a" }, { DB_INT }, { 1 }, { 0 }, { 0 }) == OK);
    /* Waits that nothing else ends. */
    int64_t messages = open_link_stream("/dev/streams/messages", OPEN_READ);
    ask_resource(CALL_RES_WAIT, (LinkValue[]){ NONE, NONE, { FOREVER } });
    ask_resource(CALL_RES_WAIT, (LinkValue[]){ NUMBERS(messages), NUMBERS(WAIT_READ), { FOREVER } });
    STEP_UNTIL(link_value("requests") == 2);
    step_for(50);

    uint64_t start_us = time_now_us();
    change_pc(true);
    CHECK(CALL(CALL_STREAM_CLOSE, { messages }) == ERROR_BAD_REQUEST);
    CHECK(link_value("requests") == 0);
    CHECK(time_now_us() - start_us < 1500000); /* the waits were over at once, and nobody waited for `ignores` */
    CHECK(is_running(ignores));
    STEP_UNTIL(!is_running(simple) && !is_running(saves));
    CHECK(exists("/tmp/saved"));
    STEP_UNTIL(!is_running(ignores));
    CHECK(time_now_us() - start_us > 1900000);
    CHECK(look_at(stays, &info) && info.parent == 0 && !info.ending);
    CHECK(process_end(stays) == OK);
    STEP_UNTIL(programs() == 0);

    Database *lost;
    DbType type;
    if (db_open("/tmp/lost.toml", OPEN_READ, &lost, NULL, 0) == OK) {
        CHECK(db_get_type(lost, "a", &type) == ERROR_NOT_FOUND && db_close(lost) == OK);
    }
}

/* The link ends at any moment of a start and of a copy. Nothing stays: a copy is whole, or not there. */
static void test_link_ends_while_working(void)
{
    size_t free_before = 0;
    int cancelled = 0;

    for (int i = 0; i < PROGRAM_ENDS; i++) {
        for (int j = 0; j < 3; j++)
            ask_program("z", "0", true);
        ask_resource(CALL_FILE_COPY, (LinkValue[]){ { .text = "/tmp/big" }, { .text = "/tmp/big 2" }, { 0 } });
        for (int j = 0; j < i % 8; j++)
            step();
        if (i % 3 == 0)
            thread_sleep((uint32_t)(i % 5));
        change_pc(i % 2);
        /* Once this is answered, all of the old one is over. */
        Error e = CALL(CALL_BLOCK_OPEN, { .text = "/tmp/big 2" }, { OPEN_READ | OPEN_WRITE });
        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
        if (e == OK) {
            int64_t block = results[0].number;

            CHECK(CALL(CALL_BLOCK_SIZE, { block }) == OK && results[0].number == BIG_SIZE);
            CHECK(CALL(CALL_BLOCK_CLOSE, { block }) == OK);
            CHECK(CALL(CALL_DB_OPEN, { .text = "/tmp" }, { OPEN_WRITE }, { 0 }) == OK);
            int64_t tmp = results[0].number;
            CHECK(CALL(CALL_DB_REMOVE, { tmp }, { .text = "big 2" }) == OK);
            CHECK(CALL(CALL_DB_CLOSE, { tmp }) == OK);
        } else {
            cancelled++;
        }
        STEP_UNTIL(programs() == 0);
        if (i == 7)
            free_before = mem_free_size();
    }
    check_all_freed(free_before);
    CHECK(cancelled > 0);
}

#define LINES 1000

static atomic_bool lines_written;

static void write_lines(void *arg)
{
    (void)arg;
    for (int i = 0; i < LINES; i++) {
        log_info("test", "line %d of the test", i);
        if (i % 8 == 0)
            thread_sleep(1);
    }
    atomic_store(&lines_written, true);
}

static void test_log_between_packets(void)
{
    char wanted[64];

    answers_count = text_size = 0;
    CHECK(thread_create("lines", write_lines, NULL, 16384, PRIORITY_NORMAL));
    for (int i = 0; i < 1000; i++)
        CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    STEP_UNTIL(atomic_load(&lines_written));
    snprintf(wanted, sizeof wanted, "line %d of the test\n", LINES - 1);
    STEP_UNTIL(strstr(text, wanted));
    CHECK(answers_count == 1000);

    int next = 0, wrong = 0;
    for (char *line = text; *line; line = strchr(line, '\n') + 1) {
        int end = 0, number;

        if (sscanf(line, "%*u.%*3u test: line %d of the test%n", &number, &end) != 1 ||
            line[end] != '\n' || number != next)
            wrong++;
        next++;
        if (!strchr(line, '\n'))
            break;
    }
    CHECK(wrong == 0 && next == LINES);
    CHECK(connection.reader.damaged == 0 && connection.missed == 0);
    CHECK(link_value("damaged") == 0 && link_value("missed") == 0);
}

/* The first leaves with five requests that run. */
static void test_next_pc(void)
{
    static const char gone[] = "pc-link: PC gone: said goodbye\n";
    size_t free_before = mem_free_size();

    CHECK(!logged(gone));
    answers_count = 0;
    for (int i = 0; i < 5; i++)
        ask_run("fake", "wait");
    STEP_UNTIL(atomic_load(&waiting) == 5);
    STEP_UNTIL(link_value("requests") == 5);
    say_goodbye();
    WAIT_SOON(!link_value("connected"));
    CHECK(!link_value("connected") && logged(gone));
    WAIT_SOON(link_value("requests") == 5);
    CHECK(link_value("requests") == 5);

    int answered = link_value("answered");
    connect_pc(folder_path());
    CHECK(connection.state == CONNECTION_OPEN && link_value("connected"));
    atomic_store(&let_go, 5);
    check_all_freed(free_before);
    step_for(100);
    CHECK(answers_count == 0 && link_value("answered") == answered);
    CHECK(atomic_load(&waiting) == 0);
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
}

static void type(const char *keys)
{
    CHECK(send(fd, keys, strlen(keys), MSG_NOSIGNAL) == (ssize_t)strlen(keys));
}

static void test_kshell(void)
{
    text_size = answers_count = 0;
    type("exit\r"); /* closed: nothing happens */
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    CHECK(connection.state == CONNECTION_OPEN);

    /* A request goes on while kshell is open, and a read that waits gets its data. */
    int64_t handle = open_link_stream("/dev/streams/bytes", OPEN_READ);
    uint32_t read = ask_resource(CALL_STREAM_READ, (LinkValue[]){ { handle }, { 10 }, { FOREVER } });
    ask_run("fake", "wait");
    STEP_UNTIL(atomic_load(&waiting) == 1);
    answers_count = 0;
    type("\x1c");
    STEP_UNTIL(connection.state == CONNECTION_PAUSED);
    STEP_UNTIL(strstr(text, "kshell> "));
    uint32_t during = ask_part("sound");
    atomic_store(&let_go, 1);
    write_here("/dev/streams/bytes", "late");
    step_for(6000); /* the silence doesn't count */
    CHECK(connection.state == CONNECTION_PAUSED && answers_count == 0);
    CHECK(atomic_load(&waiting) == 0);

    type("exit\r");
    STEP_UNTIL(connection.state == CONNECTION_OPEN);
    CHECK(wait_answer(during)->start.error == OK);
    CHECK(resource_answer(read, CALL_STREAM_READ) == OK && data_is("late"));
    STEP_UNTIL(answers_count == 3);
    CHECK(CALL(CALL_STREAM_CLOSE, { handle }) == OK);
    CHECK(link_value("damaged") == 0 && connection.reader.damaged == 0);

    type("\x1c"); /* once more */
    STEP_UNTIL(connection.state == CONNECTION_PAUSED);
    text_size = 0;
    STEP_UNTIL(strstr(text, "kshell> "));
    type("exit\r");
    STEP_UNTIL(connection.state == CONNECTION_OPEN);
}

static void test_idle(void)
{
    step_for(7000);
    CHECK(connection.state == CONNECTION_OPEN);
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    CHECK(link_value("connected"));
}

/* A HELLO of version 7, from another PC program. */
static void test_other_version(void)
{
    const PacketHeader hello = { 1, 77, 0, 0 };
    static const uint8_t version[4] = { 7 };
    uint8_t packet[PACKET_SIZE_MAX];

    send(fd, packet, packet_build(&hello, version, sizeof version, packet), MSG_NOSIGNAL);
    WAIT_SOON(!link_value("connected"));
    CHECK(!link_value("connected"));
    CHECK(logged("pc-link: PC gone: another version (7)\n"));
    close(fd);
}

static void test_silence(void)
{
    connect_pc(folder_path());
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    WAIT_SOON(!link_value("connected"));
    CHECK(!link_value("connected"));
    CHECK(logged("pc-link: PC gone: silent\n"));
    close(fd);
}

/* ---- Restarting another emulator ---- */

static _Noreturn void restart_other(const char *folder)
{
    connect_pc(folder);
    CHECK(connection.state == CONNECTION_OPEN);
    CHECK(wait_answer(ask_part("pc-link"))->start.error == OK);
    ask_run("pc-link", "restart");
    answers_count = 0;
    STEP_UNTIL(connection.state == CONNECTION_CLOSED);
    CHECK(connection.end == CONNECTION_SAID_GOODBYE && answers_count == 0);

    /* The socket closes. The first new connection may still reach the old one, and close too. */
    STEP_UNTIL(line_closed);
    uint64_t start_us = time_now_us();
    do {
        close(fd);
        connect_pc(folder);
    } while (line_closed && time_now_us() - start_us < SOON_US);
    CHECK(connection.state == CONNECTION_OPEN);
    CHECK(wait_answer(ask_part("pc-link"))->start.error == OK);
    say_goodbye();
    test_end();
}

/* As kernel/main.c. */
void kernel_main(void)
{
    if (getenv("PC_LINK_FOLDER"))
        restart_other(getenv("PC_LINK_FOLDER"));

    processes_init();
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    pc_link_init(more_actions);
    part_register(&fake);
    resolver_add("fake", open_fake, NULL);
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .queue = QUEUE }, &bytes_stream) == OK);
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .message = 32, .queue = 256 }, &messages_stream) == OK);
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .pipe = true, .queue = QUEUE }, &pipe_stream) == OK);
    resolver_add("streams", open_streams, NULL);
    process_folder_init();
    drivers_start(platform_drivers);
    fs_start();
    processes_start_thread();
    kshell_init();
    pc_link_start();
    log_info("kernel", "started");
    if (getenv("TEST_CASE")) /* another program is the PC, and ends this one */
        return;

    connect_pc(folder_path());
    CHECK(connection.state == CONNECTION_OPEN);
    test_all_places_taken(); /* first, since the threads that it needs stay */
    test_everything();
    test_changes();
    test_wrong_requests();
    test_documented_example();
    test_many_at_once();
    test_memory_full();
    test_files();
    test_results_with_errors();
    test_wrong_arguments();
    test_documented_call();
    test_many_reads();
    test_log_between_packets();
    test_next_pc();
    test_link_ends();
    test_slow_end();
    put_files();
    test_program_ends();
    test_link_ends_with_programs();
    test_link_ends_while_working();
    test_kshell();
    test_idle();
    test_other_version();
    test_silence();
    processes_end();
    test_end();
}
