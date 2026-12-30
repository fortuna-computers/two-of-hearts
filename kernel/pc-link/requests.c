#include "requests.h"

#include <assert.h>
#include <stddef.h>
#include <string.h>

#include "calls.h"
#include "introspection.h"
#include "kernel.h"
#include "loaded-test.h"
#include "packet.h"
#include "platform.h"
#include "platform_limits.h"
#include "process/calls-kernel.h"
#include "process.h"
#include "resource-calls.h"
#include "signatures.h"
#include "values.h"

static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the messages are copied as they are");
static_assert(sizeof(AnswerStart) % 8 == 0, "the struct after it must be aligned");

static_assert(PC_LINK_WORK_THREADS <= PC_LINK_WORK_THREADS_MAX, "the first ones are of those");

typedef enum {
    WAITING,
    RUNNING,  /* only its thread uses it, without the lock */
    FINISHED, /* only the thread of pc-link.c uses it, without the lock */
} State;

typedef struct Request {
    struct Request *next;
    State state;
    bool forgotten; /* its PC is gone. With the lock */
    uint32_t connection;
    uint32_t call;
    size_t request_size, answer_size;
    _Alignas(8) uint8_t request[PACKET_DATA_MAX];
    _Alignas(8) uint8_t answer[PACKET_DATA_MAX];
} Request;

static Lock requests_lock; /* covers the list, each state and all below, but for tell_finished */
/* In the order they came. Only the thread of pc-link.c adds and removes, so it may walk the list
 * without the lock. */
static Request *first;
/* The threads have a place each. It has the thread while it sleeps: it found nothing to do, and nobody has
 * woken it since. */
static Thread *asleep[PC_LINK_WORK_THREADS_MAX];
static unsigned workers_count;
static unsigned busy;          /* of the threads: with a request, or cleaning */
static unsigned running_calls; /* for resources */
static void (*tell_finished)(void);

/* What the PC opens is of this one, in /proc. NULL: not there. */
static Process *own;
static int own_number;
/* After the end of a link. Until both are false, no call for resources begins. */
static bool must_clean, cleaning;
static Thread *cleaner; /* it waits for running_calls to be 0; or NULL */

void requests_init(void (*finished)(void))
{
    lock_init(&requests_lock);
    tell_finished = finished;
}

/* ---- Carrying out ---- */

/* Fills in what follows the beginning of the answer, and its size. */
static Error run_introspect(const void *arguments, size_t arguments_size, void *answer, size_t *answer_size)
{
    IntrospectStart start;

    static_assert(sizeof(IntrospectionAction) <= PACKET_DATA_MAX - sizeof(AnswerStart),
                  "the largest answer must fit");
    if (arguments_size < sizeof start)
        return ERROR_BAD_REQUEST;
    memcpy(&start, arguments, sizeof start);
    size_t size = introspect_answer_size(start.operation);
    Error e = introspect(start.version, start.operation, (const uint8_t *)arguments + sizeof start,
                         arguments_size - sizeof start, answer, size);
    *answer_size = e == ERROR_OTHER_VERSION ? 0 : size;
    return e;
}

static bool is_forgotten(const Request *request)
{
    lock(&requests_lock);
    bool forgotten = request->forgotten;
    unlock(&requests_lock);
    return forgotten;
}

/* Only looks whether it was forgotten once process_stop_calls can find it: so one of the two always ends it. */
static Error run_resource_call(const Request *request, const void *arguments, size_t arguments_size,
                               void *answer, size_t *answer_size)
{
    HandleUse call;
    Error e = ERROR_STOPPED;

    lock(&requests_lock);
    Process *process = own;
    unlock(&requests_lock);
    if (!process)
        return ERROR_NOT_SUPPORTED;
    process_call_begin(process, &call);
    if (!is_forgotten(request))
        e = resource_call_run(process, request->call, arguments, arguments_size, answer,
                              PACKET_DATA_MAX - sizeof(AnswerStart), answer_size);
    process_call_end(&call);
    return e;
}

/* These need no process. Their arguments are few, so none has a list, and texts are all that needs memory. */
static Error run_test_call(uint32_t call, const void *arguments, size_t arguments_size, void *answer,
                           size_t *answer_size)
{
    const Signature *signature = signature_find(call);
    LinkValue given[SIGNATURE_MAX], results[SIGNATURE_MAX] = { 0 };
    size_t memory_size;
    void *memory = NULL;

    if (!values_check(signature->arguments, arguments, arguments_size, &memory_size))
        return ERROR_BAD_REQUEST;
    if (memory_size > 0 && !(memory = mem_alloc(memory_size)))
        return ERROR_NO_MEMORY;
    values_read(signature->arguments, arguments, arguments_size, memory, given);
    Error e = test_call_run(call, given, results);
    *answer_size = values_write(signature->results, results, answer, PACKET_DATA_MAX - sizeof(AnswerStart));
    mem_free(memory);
    return e;
}

static void run(Request *request)
{
    AnswerStart answer;
    size_t size = 0, arguments_size = request->request_size - sizeof(RequestStart);
    const void *arguments = request->request + sizeof(RequestStart);
    void *results = request->answer + sizeof answer;

    memcpy(&answer.number, request->request, sizeof answer.number);
    if (request->call == CALL_INTROSPECT)
        answer.error = run_introspect(arguments, arguments_size, results, &size);
    else if (resource_call_exists(request->call))
        answer.error = run_resource_call(request, arguments, arguments_size, results, &size);
    else if (test_call_exists(request->call))
        answer.error = run_test_call(request->call, arguments, arguments_size, results, &size);
    else
        answer.error = ERROR_NOT_SUPPORTED;
    memcpy(request->answer, &answer, sizeof answer);
    request->answer_size = sizeof answer + size;
}

/* ---- After the end of a link ---- */

static void wait_for_calls(void)
{
    lock(&requests_lock);
    cleaner = thread_self();
    while (running_calls > 0) {
        unlock(&requests_lock);
        thread_sleep(FOREVER);
        lock(&requests_lock);
    }
    cleaner = NULL;
    unlock(&requests_lock);
}

/* The second time for what the calls in progress opened or started meanwhile. */
static void clean(void)
{
    process_forget_all(own_number);
    wait_for_calls();
    process_forget_all(own_number);
}

/* ---- The threads ---- */

/* With the lock. */
static bool may_begin(const Request *request)
{
    return request->state == WAITING &&
           (!resource_call_exists(request->call) || (!must_clean && !cleaning));
}

/* With the lock. The oldest one that may begin, or NULL. */
static Request *find_next(void)
{
    Request *next = first;

    while (next && !may_begin(next))
        next = next->next;
    return next;
}

/* With the lock. Each that is awake looks for work again before it sleeps, so one is enough for each piece
 * of work. */
static void wake_one(void)
{
    for (unsigned i = 0; i < workers_count; i++)
        if (asleep[i]) {
            thread_wake(asleep[i]);
            asleep[i] = NULL;
            return;
        }
}

static void wake_all(void)
{
    for (unsigned i = 0; i < workers_count; i++)
        wake_one();
}

/* False: there is nothing to do, and the thread counts as asleep from now on. *request is NULL: to clean. */
static bool begin_next(Thread **place, Request **request)
{
    lock(&requests_lock);
    *request = NULL;
    bool cleans = must_clean && !cleaning;
    if (cleans) {
        must_clean = false;
        cleaning = true;
    } else if ((*request = find_next())) {
        (*request)->state = RUNNING;
        running_calls += resource_call_exists((*request)->call);
    }
    bool any = cleans || *request;
    busy += any;
    *place = any ? NULL : thread_self();
    unlock(&requests_lock);
    return any;
}

/* From here on the request is the link's, which may free it at once. */
static void set_finished(Request *request)
{
    lock(&requests_lock);
    busy--;
    running_calls -= resource_call_exists(request->call);
    request->state = FINISHED;
    if (cleaner && running_calls == 0)
        thread_wake(cleaner);
    unlock(&requests_lock);
}

static void set_cleaned(void)
{
    lock(&requests_lock);
    busy--;
    cleaning = false;
    wake_all(); /* for the calls that waited for it */
    unlock(&requests_lock);
}

static void run_requests(void *arg)
{
    Request *request;

    for (;;) {
        while (!begin_next(arg, &request))
            thread_sleep(FOREVER);
        if (request) {
            run(request);
            set_finished(request);
            tell_finished();
        } else {
            clean();
            set_cleaned();
        }
    }
}

/* Only at the start and in the thread of the link, so never two at once. False: no memory. */
static bool add_worker(void)
{
    lock(&requests_lock);
    Thread **place = &asleep[workers_count++]; /* first, so that whoever wakes them sees it */
    unlock(&requests_lock);
    if (thread_create("pc-link-work", run_requests, place, PC_LINK_WORK_STACK_SIZE, PRIORITY_NORMAL))
        return true;
    lock(&requests_lock);
    workers_count--;
    unlock(&requests_lock);
    return false;
}

/* There is more to do. If all are busy, one more thread, and without memory for it the work waits. */
static void find_worker(void)
{
    unsigned work = 0;

    lock(&requests_lock);
    for (const Request *r = first; r; r = r->next)
        work += r->state == WAITING;
    work += must_clean;
    bool too_few = work > workers_count - busy && workers_count < PC_LINK_WORK_THREADS_MAX;
    wake_one();
    unlock(&requests_lock);
    if (too_few)
        add_worker();
}

void requests_add_to_proc(void)
{
    int number;

    lock(&requests_lock);
    bool there = own;
    unlock(&requests_lock);
    if (there)
        return;
    Error e = process_add_module("pc-link", &number);
    if (e == ERROR_NOT_SUPPORTED)
        return;
    if (e != OK)
        kernel_crash("cannot put the PC link in /proc: %s", error_text(e));
    lock(&requests_lock);
    own_number = number;
    own = process_use(number); /* for ever */
    unlock(&requests_lock);
}

void requests_start(void)
{
    requests_add_to_proc(); /* not in the test build, which starts the link before the programs */
    for (unsigned i = 0; i < PC_LINK_WORK_THREADS; i++)
        if (!add_worker())
            kernel_crash("cannot create the threads for the PC's requests");
}

/* ---- For the thread of the link ---- */

/* Only this thread changes that mark, so it needs no lock. */
static bool any_forgotten(void)
{
    const Request *request = first;

    while (request && !request->forgotten)
        request = request->next;
    return request;
}

Error requests_add(uint32_t connection, const void *message, size_t size)
{
    if (requests_open() == REQUESTS_MAX)
        return any_forgotten() ? ERROR_NOTHING_NOW : ERROR_BAD_REQUEST;
    Request *request = mem_alloc(sizeof *request);
    if (!request)
        return ERROR_NO_MEMORY;
    request->next = NULL;
    request->state = WAITING;
    request->forgotten = false;
    request->connection = connection;
    request->request_size = size;
    memcpy(request->request, message, size);
    memcpy(&request->call, request->request + offsetof(RequestStart, call), sizeof request->call);

    lock(&requests_lock);
    Request **end = &first;
    while (*end)
        end = &(*end)->next;
    *end = request;
    unlock(&requests_lock);

    find_worker();
    return OK;
}

/* Removes those that wait. */
static void forget_waiting(void)
{
    Request **place = &first;

    while (*place) {
        Request *request = *place;

        lock(&requests_lock);
        bool waits = request->state == WAITING;
        if (waits)
            *place = request->next;
        else
            request->forgotten = true;
        unlock(&requests_lock);
        if (waits)
            mem_free(request);
        else
            place = &request->next;
    }
}

void requests_forget(void)
{
    forget_waiting();
    lock(&requests_lock);
    Process *process = own;
    must_clean = own;
    unlock(&requests_lock);
    if (process) {
        process_stop_calls(process); /* or all the threads could be waiting, and none left to clean */
        find_worker();
    }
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

unsigned requests_threads(void)
{
    lock(&requests_lock);
    unsigned count = workers_count;
    unlock(&requests_lock);
    return count;
}
