/* For the tests of code_run: a program running in a thread of its own. */
#ifndef RUNNING_H
#define RUNNING_H

#include "test.h"

typedef struct {
    Code *code;
    CodeRun run;
    CodeEnd end;
    Thread *thread, *owner;
    atomic_bool over;     /* code_run has returned */
    atomic_bool released; /* the owner won't use the thread any more */
} Running;

/* With a library, or NULL. */
static inline Code *load_with(const char *name, const char *library)
{
    CodeFile files[2] = { { .name = name }, { .name = library } };
    Code *code = NULL;

    files[0].content = program_file(name, &files[0].size);
    if (library)
        files[1].content = library_file(library, &files[1].size);
    CodeStatus status = code_load(files, library ? 2 : 1, &code);
    for (int i = 0; i < 2; i++)
        mem_free((void *)files[i].content);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
    return code;
}

static inline Code *load(const char *name)
{
    return load_with(name, NULL);
}

static inline void running_thread(void *arg)
{
    Running *r = arg;

    code_run(r->code, &r->run, &r->end);
    atomic_store(&r->over, true);
    thread_wake(r->owner);
    /* Not woken for this: it could have seen the change by itself, and ended. */
    while (!atomic_load(&r->released))
        thread_sleep(1);
    atomic_store(&r->over, false); /* the last use of r */
}

/* The Running must stay until finish returns. */
static inline void start_running_with(Running *r, Code *code, const CodeRun *run)
{
    *r = (Running){ .code = code, .run = *run, .owner = thread_self() };
    r->thread = thread_create("program", running_thread, r, 65536, PRIORITY_NORMAL);
    CHECK(r->thread != NULL);
    if (!r->thread)
        test_end();
}

static inline void start_running(Running *r, Code *code, GateHandler *handler, void *context)
{
    start_running_with(r, code, &(CodeRun){ .handler = handler, .context = context });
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
