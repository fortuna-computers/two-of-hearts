/* The module pc-link, whose PC is this program too: a thread of the kernel, over the socket.
 * With PC_LINK_FOLDER it is only a PC, and restarts the emulator that has that folder
 * (test/pc/emulator.sh). With TEST_CASE=computer it is only a computer, whose part "fake" can crash
 * (test/pc/pc-link.py). */
#include <errno.h>
#include <poll.h>
#include <stdlib.h>

#include "calls.h"
#include "driver.h"
#include "fs.h"
#include "introspection.h"
#include "kernel.h"
#include "kshell.h"
#include "link-user.h"
#include "log.h"
#include "pc-link/connection.h"
#include "pc-link/pc-link.h"
#include "pc-link/requests.h"
#include "pc.h"
#include "process.h"
#include "ramdisk.h"
#include "rom.h"
#include "resolver.h"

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
    _Alignas(8) uint8_t data[sizeof(IntrospectionAction)];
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
    RequestStart start = { ++last_number, call, version, operation };
    uint8_t message[sizeof start + sizeof *request];

    memcpy(message, &start, sizeof start);
    memcpy(message + sizeof start, request, size);
    STEP_UNTIL(connection_send(&connection, message, sizeof start + size));
    return start.number;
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
    answer = wait_answer(ask_call(CALL_SLEEP, 0, 0, &request, 0));
    CHECK(answer->start.error == ERROR_NOT_SUPPORTED && answer->size == 0);
    answer = wait_answer(ask_call(99, 0, 0, &request, sizeof request));
    CHECK(answer->start.error == ERROR_NOT_SUPPORTED && answer->size == 0);

    /* Only up to the last text used. */
    answer = wait_answer(ask_call(CALL_INTROSPECT, INTROSPECTION_VERSION, INTROSPECTION_PART,
                                  &request, offsetof(IntrospectionRequest, texts)));
    CHECK(answer->start.error == OK && answer->size == sizeof(IntrospectionPart));
    /* The largest message. */
    static uint8_t large[PACKET_DATA_MAX];
    RequestStart start = { ++last_number, CALL_INTROSPECT, INTROSPECTION_VERSION,
                           INTROSPECTION_PART };
    memcpy(large, &start, sizeof start);
    CHECK(connection_send(&connection, large, sizeof large));
    answer = wait_answer(start.number);
    CHECK(answer->start.error == ERROR_BAD_REQUEST);

    size_t before = answers_count;
    CHECK(connection_send(&connection, large, sizeof(RequestStart) - 1));
    CHECK(wait_answer(ask_part("sound"))->start.error == OK);
    CHECK(answers_count == before + 1);
    CHECK(logged("pc-link: ERROR: a request of 15 bytes is too short\n"));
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

/* All the threads busy, for longer than the silence that ends a connection. */
static void test_all_places_taken(void)
{
    size_t free_before = mem_free_size();
    uint32_t next = 0;

    answers_count = 0;
    for (int i = 0; i < 4; i++)
        ask_run("fake", "wait");
    STEP_UNTIL(atomic_load(&waiting) == 4);
    for (int i = 4; i < REQUESTS_MAX; i++) {
        uint32_t number = ask_part("sound");
        if (i == 4)
            next = number;
    }
    uint32_t too_many = ask_part("sound");
    const Answer *answer = wait_answer(too_many);
    CHECK(answer->start.error == ERROR_BAD_REQUEST && answer->size == 0);
    CHECK(link_value("requests") == REQUESTS_MAX);

    step_for(6000);
    CHECK(connection.state == CONNECTION_OPEN);
    CHECK(answers_count == 1);
    atomic_store(&let_go, 1);
    CHECK(wait_answer(next)->start.error == OK);
    atomic_store(&let_go, 3);
    STEP_UNTIL(answers_count == REQUESTS_MAX + 1);
    check_all_freed(free_before);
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

/* The first leaves with four requests that run and one that waits. */
static void test_next_pc(void)
{
    static const char gone[] = "pc-link: PC gone: said goodbye\n";
    size_t free_before = mem_free_size();

    CHECK(!logged(gone));
    for (int i = 0; i < 4; i++)
        ask_run("fake", "wait");
    STEP_UNTIL(atomic_load(&waiting) == 4);
    ask_run("fake", "wait");
    STEP_UNTIL(link_value("requests") == 5);
    say_goodbye();
    WAIT_SOON(!link_value("connected"));
    CHECK(!link_value("connected") && logged(gone));
    WAIT_SOON(link_value("requests") == 4);
    CHECK(link_value("requests") == 4);

    int answered = link_value("answered");
    connect_pc(folder_path());
    CHECK(connection.state == CONNECTION_OPEN && link_value("connected"));
    atomic_store(&let_go, 4);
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

    /* A request goes on while kshell is open. */
    ask_run("fake", "wait");
    STEP_UNTIL(atomic_load(&waiting) == 1);
    answers_count = 0;
    type("\x1c");
    STEP_UNTIL(connection.state == CONNECTION_PAUSED);
    STEP_UNTIL(strstr(text, "kshell> "));
    uint32_t during = ask_part("sound");
    atomic_store(&let_go, 1);
    step_for(6000); /* the silence doesn't count */
    CHECK(connection.state == CONNECTION_PAUSED && answers_count == 0);
    CHECK(atomic_load(&waiting) == 0);

    type("exit\r");
    STEP_UNTIL(connection.state == CONNECTION_OPEN);
    CHECK(wait_answer(during)->start.error == OK);
    STEP_UNTIL(answers_count == 2);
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
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
    pc_link_start();
    log_info("kernel", "started");
    if (getenv("TEST_CASE")) /* another program is the PC, and ends this one */
        return;

    connect_pc(folder_path());
    CHECK(connection.state == CONNECTION_OPEN);
    test_everything();
    test_changes();
    test_wrong_requests();
    test_documented_example();
    test_many_at_once();
    test_memory_full();
    test_all_places_taken();
    test_log_between_packets();
    test_next_pc();
    test_kshell();
    test_idle();
    test_other_version();
    test_silence();
    processes_end();
    test_end();
}
