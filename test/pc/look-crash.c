/* What kshell sees of a program after a crash (process_details and the others): with each lock taken by a thread
 * that will never run again, and with damaged lists. TEST_CASE says which; test/pc/crashes.sh runs them. */
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include "../kernel/look-tests.h"

#include "kernel.h"
#include "part.h"
#include "process/locks.h"
#include "resolver/waits.h"
#include "stream.h"

#define BAD ((void *)8)

static Started holder, waiting, pieces, in_library;
static size_t pieces_memory;

/* holder has two locks, waiting wants one of them, and pieces has more memory. */
static void start_programs(void)
{
    look_tests_init();
    start_holder(&holder);
    start_waiting(&waiting, "w", FILE_PATH, "");
    WAIT_SOON(waits_for(waiting.number, 1, THREAD_WAITS_LOCK, FILE_PATH));
    CHECK(waits_for(waiting.number, 1, THREAD_WAITS_LOCK, FILE_PATH));
    pieces_memory = start_two_pieces(&pieces);
    start_in_library(&in_library);
}

/* As the crash call, but the test goes on. */
static void crash(void)
{
    threads_freeze();
    parts_crashed();
}

/* All is as before the crash. */
static void check_all(void)
{
    ProcessDetails details;
    ProcessOpenThing thing;
    bool file, other;

    CHECK(process_details(pieces.number, &details) == LOOK_OK && !details.paused);
    CHECK(details.pieces == 2 && details.pieces_memory == pieces_memory && details.memory > pieces_memory);
    CHECK(process_open_thing(holder.number, 0, &thing) == LOOK_OK);
    CHECK(thing.type == HANDLE_STREAM && !thing.inherited && strcmp(thing.path, PIPE_PATH) == 0);
    CHECK(process_open_thing(holder.number, 99, &thing) == LOOK_NONE);
    CHECK(waits_for(holder.number, 1, THREAD_WAITS_THING, PIPE_PATH));
    CHECK(waits_for(holder.number, 2, THREAD_WAITS_LOCK, LINK_PATH));
    CHECK(waits_for(waiting.number, 1, THREAD_WAITS_LOCK, FILE_PATH));
    CHECK(waits_for(pieces.number, 1, THREAD_WAITS_TIME, ""));
    CHECK(holder_is(holder.number, 2, holder.number, 1) && holder_is(waiting.number, 1, holder.number, 1));
    CHECK(thread_of(holder.number, 1).has_position && thread_of(holder.number, 1).since_us > 0);
    CHECK(!thread_of(holder.number, 1).position.library[0]);
    CHECK(thread_of(in_library.number, 1).has_position);
    CHECK(strcmp(thread_of(in_library.number, 1).position.library, "s") == 0);
    CHECK(locks_of(holder.number, 1, &file, &other) == 2 && file && other);
    CHECK(process_details(9999, &details) == LOOK_NONE);
}

/* ---- Each lock is taken ---- */

static OpenResource *open_other(void)
{
    OpenResource *open;

    CHECK(resolver_open(PIPE_PATH, OPEN_READ, &open) == OK);
    return open;
}

static atomic_int stuck;

/* A thread that touched what isn't there stays in the middle of what it was doing, with its lock. */
static void stay(int signal)
{
    (void)signal;
    atomic_fetch_add(&stuck, 1);
    for (;;)
        pause();
}

static void with_processes_lock(void)
{
    lock(&processes_lock);
    *(volatile int *)BAD = 1;
}

static void with_handles_lock(void)
{
    static Process own = { .number = 77, .handles = { .places = BAD, .size = 8 } };
    void *open;

    handle_begin(&own, 1, HANDLE_STREAM, &open);
}

static void with_locks_lock(void)
{
    static const Process own = { .number = 78 };
    bool died;

    resource_lock(&own, open_other(), BAD, 0, &died);
}

static void with_pieces_lock(void)
{
    static Process own = { .number = 79, .pieces = { .last = BAD } };
    void *address;
    size_t size;

    process_memory_more(&own, &address, &size);
}

static void with_waits_lock(void)
{
    static Waiter waiter;

    waits_begin(&waiter, BAD, 1, FOREVER);
    waits_wake(NULL);
}

static void run_stuck(void *arg)
{
    (*(void (*const *)(void))arg)();
    test_check(false, __FILE__, __LINE__, "it wasn't stuck");
}

static void test_locks(void)
{
    /* The one of the waits is the last, since the others may wait. */
    static void (*const with[])(void) = { with_processes_lock, with_pieces_lock, with_locks_lock,
                                          with_handles_lock, with_waits_lock };
    const int count = (int)(sizeof with / sizeof with[0]);
    struct sigaction action = { .sa_handler = stay };

    start_programs();
    sigaction(SIGSEGV, &action, NULL);
    for (int i = 0; i < count; i++) {
        CHECK(thread_create("stuck", run_stuck, (void *)&with[i], 16 * KB, PRIORITY_NORMAL));
        WAIT_SOON(atomic_load(&stuck) == i + 1);
        CHECK(atomic_load(&stuck) == i + 1);
    }
    crash();
    check_all();
}

/* ---- Damaged lists ---- */

static LookResult details_result(int number)
{
    ProcessDetails details;

    return process_details(number, &details);
}

static LookResult open_result(int number, size_t index)
{
    ProcessOpenThing thing;

    return process_open_thing(number, index, &thing);
}

static LookResult thread_result(int number, int thread)
{
    ProcessThreadDetails details;

    return process_thread_details(number, thread, &details);
}

/* Each pointer of a list leads to itself, to nothing and to an odd address, and then is right again. */
#define WITH_DAMAGE(pointer, itself, check)                                   \
    do {                                                                      \
        void *before = (void *)(pointer);                                     \
        void *const wrong[] = { (itself), BAD, (char *)(itself) + 1 };        \
                                                                              \
        for (size_t w = 0; w < sizeof wrong / sizeof wrong[0]; w++) {         \
            (pointer) = wrong[w];                                             \
            CHECK(check);                                                     \
        }                                                                     \
        (pointer) = before;                                                   \
        check_all();                                                          \
    } while (0)

/* Without looking at who has the lock, which only after the crash is safe here. */
static bool uses(int number, const char *path)
{
    Process *process = process_use(number);
    ThreadLook look = { 0 };
    bool same = false;

    CHECK(process && process_thread_look(process, 1, &look));
    if (look.waits_for) {
        same = strcmp(shared_path(look.waits_for), path) == 0;
        shared_leave(process, look.waits_for);
    }
    process_leave(process);
    return same;
}

static void test_damaged(void)
{
    static Process own = { .number = 77 };
    static char endless[5000];
    static Waiter waiter;
    static WaitItem item;
    static HandleUse call;
    OpenResource *open;
    Stream *stream;
    Started wants;
    long handle;
    int module_number;
    bool died;

    /* The oldest wait is this one, so what is behind it is all the others. */
    look_tests_init();
    waits_begin(&waiter, &item, 1, FOREVER);
    start_holder(&holder);
    start_waiting(&waiting, "w", FILE_PATH, "");
    WAIT_SOON(waits_for(waiting.number, 1, THREAD_WAITS_LOCK, FILE_PATH));
    /* The lock of a process that is nowhere. */
    create_shared("block", "block", "size", NULL, 4);
    CHECK(resolver_open("/shared/block", OPEN_READ, &open) == OK);
    CHECK(resource_lock(BAD, open, "", 0, &died) == OK);
    start_waiting(&wants, "w", "/shared/block", "");
    WAIT_SOON(uses(wants.number, "/shared/block"));
    CHECK(uses(wants.number, "/shared/block"));
    start_in_library(&in_library);
    pieces_memory = start_two_pieces(&pieces);
    CHECK(process_add_module("module", &module_number) == OK);
    Process *module = process_use(module_number), *program = process_use(holder.number);
    Process *with_pieces = process_use(pieces.number);
    memset(endless, 'a', sizeof endless - 1);
    CHECK(stream_open(FILE_PATH, OPEN_READ, &stream, 0) == OK);
    CHECK(handle_add(module, HANDLE_STREAM, stream, endless, &handle) == OK);
    process_call_begin(&own, &call); /* the newest */

    crash();
    check_all();
    CHECK(open_result(module_number, 0) == LOOK_DAMAGED && open_result(module_number, 1) == LOOK_NONE);
    CHECK(thread_result(wants.number, 1) == LOOK_DAMAGED);

    /* The module is the newest, so it is before the damage. */
    WITH_DAMAGE(module->next, module, details_result(module_number) == LOOK_OK &&
                details_result(holder.number) == LOOK_DAMAGED && open_result(holder.number, 0) == LOOK_DAMAGED &&
                thread_result(holder.number, 1) == LOOK_DAMAGED);
    WITH_DAMAGE(program->threads->next, program->threads, thread_result(holder.number, 1) == LOOK_OK &&
                thread_result(holder.number, 2) == LOOK_DAMAGED);
    WITH_DAMAGE(call.next, &call, thread_result(holder.number, 1) == LOOK_DAMAGED);
    WITH_DAMAGE(waiter.next, &waiter, thread_result(holder.number, 1) == LOOK_DAMAGED);
    void **first_piece = (void **)(void *)with_pieces->pieces.last; /* its next one comes first */
    WITH_DAMAGE(*first_piece, first_piece, details_result(pieces.number) == LOOK_DAMAGED);

    HandlePlace *places = program->handles.places;
    WITH_DAMAGE(places[0].shared, BAD, open_result(holder.number, 0) == LOOK_DAMAGED &&
                open_result(holder.number, 1) == LOOK_OK);
    program->handles.places = BAD;
    CHECK(open_result(holder.number, 0) == LOOK_DAMAGED);
    program->handles.places = places;
    size_t size = program->handles.size;
    program->handles.size = 1000000;
    CHECK(open_result(holder.number, 0) == LOOK_DAMAGED);
    program->handles.size = size;
    check_all();
}

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");

    if (wanted && strcmp(wanted, "locks") == 0)
        test_locks();
    else if (wanted && strcmp(wanted, "damaged") == 0)
        test_damaged();
    else
        CHECK(!"no such case");
    kernel_crash("%d checks failed", atomic_load(&test_failures));
}
