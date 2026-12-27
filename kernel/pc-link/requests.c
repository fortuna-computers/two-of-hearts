#include "requests.h"

#include <assert.h>
#include <string.h>

#include "calls.h"
#include "introspection.h"
#include "kernel.h"
#include "packet.h"
#include "platform.h"

#define THREADS 4
#define STACK (16 * 1024) /* an action may start drivers */

static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the messages are copied as they are");
static_assert(sizeof(AnswerStart) % 8 == 0, "the struct after it must be aligned");

typedef enum {
    FREE,
    WAITING,
    RUNNING,  /* only its thread uses it, without the lock */
    FINISHED, /* only the thread of pc-link.c uses it, without the lock */
} State;

typedef struct {
    State state;
    uint32_t connection;
    uint64_t order; /* they begin in the order they came */
    size_t request_size, answer_size;
    _Alignas(8) uint8_t request[PACKET_DATA_MAX];
    _Alignas(8) uint8_t answer[PACKET_DATA_MAX];
} Place;

static Lock requests_lock; /* covers all below, but what State says */
static Place *places;
static uint64_t last_order;
static Thread *threads[THREADS]; /* set before the first request */
static void (*tell_finished)(void);

void requests_init(void (*finished)(void))
{
    lock_init(&requests_lock);
    tell_finished = finished;
    places = mem_alloc(REQUESTS_MAX * sizeof *places);
    if (!places)
        kernel_crash("no memory for the requests of the PC link");
    for (unsigned i = 0; i < REQUESTS_MAX; i++)
        places[i].state = FREE;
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

static void run(Place *place)
{
    RequestStart start;
    AnswerStart answer;
    size_t size = 0;

    memcpy(&start, place->request, sizeof start);
    answer.number = start.number;
    if (start.call == CALL_INTROSPECT)
        answer.error = run_introspect(&start, place->request + sizeof start,
                                      place->request_size - sizeof start,
                                      place->answer + sizeof answer, &size);
    else
        answer.error = ERROR_NOT_SUPPORTED;
    memcpy(place->answer, &answer, sizeof answer);
    place->answer_size = sizeof answer + size;
}

/* The oldest one that waits, or NULL. */
static Place *begin_next(void)
{
    Place *next = NULL;

    lock(&requests_lock);
    for (Place *p = places; p < places + REQUESTS_MAX; p++)
        if (p->state == WAITING && (!next || p->order < next->order))
            next = p;
    if (next)
        next->state = RUNNING;
    unlock(&requests_lock);
    return next;
}

static void set_state(Place *place, State state)
{
    lock(&requests_lock);
    place->state = state;
    unlock(&requests_lock);
}

static void run_requests(void *arg)
{
    Place *place;

    (void)arg;
    for (;;) {
        while (!(place = begin_next()))
            thread_sleep(FOREVER);
        run(place);
        set_state(place, FINISHED);
        tell_finished();
    }
}

void requests_start(void)
{
    for (unsigned i = 0; i < THREADS; i++) {
        threads[i] = thread_create("pc-link-work", run_requests, NULL, STACK, PRIORITY_NORMAL);
        if (!threads[i])
            kernel_crash("cannot create the threads for the PC's requests");
    }
}

/* ---- For the thread of the link ---- */

bool requests_add(uint32_t connection, const void *message, size_t size)
{
    Place *place = places;

    lock(&requests_lock);
    while (place < places + REQUESTS_MAX && place->state != FREE)
        place++;
    if (place == places + REQUESTS_MAX) {
        unlock(&requests_lock);
        return false;
    }
    place->connection = connection;
    place->order = ++last_order;
    place->request_size = size;
    memcpy(place->request, message, size);
    place->state = WAITING;
    unlock(&requests_lock);

    for (unsigned i = 0; i < THREADS; i++) /* one of them will take it */
        thread_wake(threads[i]);
    return true;
}

void requests_forget(void)
{
    lock(&requests_lock);
    for (Place *p = places; p < places + REQUESTS_MAX; p++)
        if (p->state == WAITING)
            p->state = FREE;
    unlock(&requests_lock);
}

static bool is_finished(const Place *place)
{
    lock(&requests_lock);
    bool finished = place->state == FINISHED;
    unlock(&requests_lock);
    return finished;
}

void requests_send(uint32_t connection, bool (*send)(const void *answer, size_t size))
{
    for (Place *p = places; p < places + REQUESTS_MAX; p++) {
        if (!is_finished(p))
            continue;
        if (p->connection == connection && !send(p->answer, p->answer_size))
            return;
        set_state(p, FREE);
    }
}

unsigned requests_open(void)
{
    unsigned count = 0;

    lock(&requests_lock);
    for (const Place *p = places; p < places + REQUESTS_MAX; p++)
        count += p->state != FREE;
    unlock(&requests_lock);
    return count;
}
