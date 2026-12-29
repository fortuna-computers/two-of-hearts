#include "requests.h"

#include <assert.h>
#include <string.h>

#include "calls.h"
#include "introspection.h"
#include "kernel.h"
#include "packet.h"
#include "platform.h"
#include "platform_limits.h"
#include "process.h"

static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the messages are copied as they are");
static_assert(sizeof(AnswerStart) % 8 == 0, "the struct after it must be aligned");

typedef enum {
    WAITING,
    RUNNING,  /* only its thread uses it, without the lock */
    FINISHED, /* only the thread of pc-link.c uses it, without the lock */
} State;

typedef struct Request {
    struct Request *next;
    State state;
    uint32_t connection;
    size_t request_size, answer_size;
    _Alignas(8) uint8_t request[PACKET_DATA_MAX];
    _Alignas(8) uint8_t answer[PACKET_DATA_MAX];
} Request;

static Lock requests_lock; /* covers the list and each state */
/* In the order they came. Only the thread of pc-link.c adds and removes, so it may walk the list
 * without the lock. */
static Request *first;
static Thread *threads[PC_LINK_WORK_THREADS]; /* set before the first request */
static void (*tell_finished)(void);
static int own_number; /* in /proc, as the parent of what the PC starts; 0: not there */

void requests_init(void (*finished)(void))
{
    lock_init(&requests_lock);
    tell_finished = finished;
}

/* ---- Carrying out ---- */

/* Fills in what follows the beginning of the answer, and its size. */
static Error run_introspect(const RequestStart *start, const void *request, size_t request_size,
                            void *answer, size_t *answer_size)
{
    size_t size = introspect_answer_size(start->operation);

    static_assert(sizeof(IntrospectionAction) <= PACKET_DATA_MAX - sizeof(AnswerStart),
                  "the largest answer must fit");
    Error e = introspect(start->version, start->operation, request, request_size, answer, size);
    *answer_size = e == ERROR_OTHER_VERSION ? 0 : size;
    return e;
}

static void run(Request *request)
{
    RequestStart start;
    AnswerStart answer;
    size_t size = 0;

    memcpy(&start, request->request, sizeof start);
    answer.number = start.number;
    if (start.call == CALL_INTROSPECT)
        answer.error = run_introspect(&start, request->request + sizeof start,
                                      request->request_size - sizeof start,
                                      request->answer + sizeof answer, &size);
    else
        answer.error = ERROR_NOT_SUPPORTED;
    memcpy(request->answer, &answer, sizeof answer);
    request->answer_size = sizeof answer + size;
}

/* The oldest one that waits, or NULL. */
static Request *begin_next(void)
{
    lock(&requests_lock);
    Request *next = first;
    while (next && next->state != WAITING)
        next = next->next;
    if (next)
        next->state = RUNNING;
    unlock(&requests_lock);
    return next;
}

/* From here on the request is the link's, which may free it at once. */
static void set_finished(Request *request)
{
    lock(&requests_lock);
    request->state = FINISHED;
    unlock(&requests_lock);
}

static void run_requests(void *arg)
{
    Request *request;

    (void)arg;
    for (;;) {
        while (!(request = begin_next()))
            thread_sleep(FOREVER);
        run(request);
        set_finished(request);
        tell_finished();
    }
}

/* Not there in the test build, which starts the link before the programs. */
static void add_to_proc(void)
{
    Error e = process_add_module("pc-link", &own_number);

    if (e != OK && e != ERROR_NOT_SUPPORTED)
        kernel_crash("cannot put the PC link in /proc: %s", error_text(e));
}

void requests_start(void)
{
    add_to_proc();
    for (unsigned i = 0; i < PC_LINK_WORK_THREADS; i++) {
        threads[i] = thread_create("pc-link-work", run_requests, NULL, PC_LINK_WORK_STACK_SIZE,
                                   PRIORITY_NORMAL);
        if (!threads[i])
            kernel_crash("cannot create the threads for the PC's requests");
    }
}

/* ---- For the thread of the link ---- */

Error requests_add(uint32_t connection, const void *message, size_t size)
{
    if (requests_open() == REQUESTS_MAX)
        return ERROR_BAD_REQUEST;
    Request *request = mem_alloc(sizeof *request);
    if (!request)
        return ERROR_NO_MEMORY;
    request->next = NULL;
    request->state = WAITING;
    request->connection = connection;
    request->request_size = size;
    memcpy(request->request, message, size);

    lock(&requests_lock);
    Request **end = &first;
    while (*end)
        end = &(*end)->next;
    *end = request;
    unlock(&requests_lock);

    for (unsigned i = 0; i < PC_LINK_WORK_THREADS; i++) /* one of them will take it */
        thread_wake(threads[i]);
    return OK;
}

void requests_forget(void)
{
    Request **place = &first;

    while (*place) {
        Request *request = *place;

        lock(&requests_lock);
        bool waits = request->state == WAITING;
        if (waits)
            *place = request->next;
        unlock(&requests_lock);
        if (waits)
            mem_free(request);
        else
            place = &request->next;
    }
    if (own_number)
        process_forget_all(own_number);
}

static bool is_finished(const Request *request)
{
    lock(&requests_lock);
    bool finished = request->state == FINISHED;
    unlock(&requests_lock);
    return finished;
}

void requests_send(uint32_t connection, bool (*send)(const void *answer, size_t size))
{
    Request **place = &first;

    while (*place) {
        Request *request = *place;

        if (!is_finished(request)) {
            place = &request->next;
            continue;
        }
        if (request->connection == connection && !send(request->answer, request->answer_size))
            return;
        lock(&requests_lock);
        *place = request->next;
        unlock(&requests_lock);
        mem_free(request);
    }
}

unsigned requests_open(void)
{
    unsigned count = 0;

    for (const Request *r = first; r; r = r->next)
        count++;
    return count;
}
