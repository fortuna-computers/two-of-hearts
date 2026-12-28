/* For the tests of code_run: a program running in a thread of its own. */
#ifndef RUNNING_H
#define RUNNING_H

#include "test.h"

typedef struct {
    Code *code;
    GateHandler *handler;
    void *context;
    CodeEnd end;
    Thread *thread, *owner;
    atomic_bool over;     /* code_run has returned */
    atomic_bool released; /* the owner won't use the thread any more */
} Running;

static inline Code *load(const char *name)
{
    size_t size;
    void *file = program_file(name, &size);
    Code *code = NULL;
    CodeStatus status = code_load(name, file, size, &code);

    mem_free(file);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
    return code;
}

static inline void running_thread(void *arg)
{
    Running *r = arg;

    code_run(r->code, r->handler, r->context, &r->end);
    atomic_store(&r->over, true);
    thread_wake(r->owner);
    /* Not woken for this: it could have seen the change by itself, and ended. */
    while (!atomic_load(&r->released))
        thread_sleep(1);
    atomic_store(&r->over, false); /* the last use of r */
}

/* The Running must stay until finish returns. */
static inline void start_running(Running *r, Code *code, GateHandler *handler, void *context)
{
    *r = (Running){ .code = code, .handler = handler, .context = context, .owner = thread_self() };
    r->thread = thread_create("program", running_thread, r, 65536, PRIORITY_NORMAL);
    CHECK(r->thread != NULL);
    if (!r->thread)
        test_end();
}

/* Waits until the program is over, and for its thread to let go of r. */
static inline CodeEnd finish(Running *r)
{
    while (!atomic_load(&r->over))
        thread_sleep(FOREVER);

    CodeEnd end = r->end;

    atomic_store(&r->released, true);
    while (atomic_load(&r->over))
        thread_sleep(1);
    return end;
}

static inline CodeEnd run(Code *code, GateHandler *handler, void *context)
{
    Running r;

    start_running(&r, code, handler, context);
    return finish(&r);
}

static inline void check_finished(CodeEnd end, int result)
{
    CHECK(end.reason == CODE_FINISHED);
    CHECK(end.result == result);
}

/* what, where: how the texts begin. */
static inline void check_crash(const char *name, const char *what, const char *where)
{
    Code *code = load(name);
    CodeEnd end = run(code, NULL, NULL);

    CHECK(end.reason == CODE_CRASHED);
    CHECK(strncmp(end.what, what, strlen(what)) == 0);
    CHECK(strncmp(end.where, where, strlen(where)) == 0);
    if (atomic_load(&test_failures) > 0) {
        test_print(end.what);
        test_print(" | ");
        test_print(end.where);
        test_print("\n");
    }
    code_unload(code);
}

#endif
