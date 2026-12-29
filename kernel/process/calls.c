/* The kernel's side of the gate: what each numbered call does. */
#include "calls.h"

#include "introspection.h"
#include "log.h"
#include "process_internal.h"

static long call_exit(Process *process, const long args[6])
{
    process_finish(process, (int)args[0]);
    return 0;
}

static long call_sleep(Process *process, const long args[6])
{
    uint32_t ms = (uint32_t)args[0];
    uint64_t now = time_now_us(), end = now + (uint64_t)ms * 1000;

    while (!atomic_load(&process->ending) && (ms == FOREVER || now < end)) {
        thread_sleep(ms == FOREVER ? FOREVER : (uint32_t)((end - now + 999) / 1000));
        now = time_now_us();
    }
    return 0;
}

static long call_log(Process *process, const long args[6])
{
    const char *text = (const char *)args[0];
    size_t size = (size_t)args[1];

    if (!process_memory_ok(process, text, size, false))
        return 0;
    /* One byte more than fits is enough for the log to see that it must cut. */
    int length = size > LOG_LINE_MAX ? LOG_LINE_MAX + 1 : (int)size;
    log_info(process->name, "%.*s", length, text);
    return 0;
}

static long call_introspect(Process *process, const long args[6])
{
    const void *request = (const void *)args[2];
    size_t request_size = (size_t)args[3];
    void *answer = (void *)args[4];
    size_t answer_size = (size_t)args[5];

    if (!process_memory_ok(process, request, request_size, false) ||
        !process_memory_ok(process, answer, answer_size, true))
        return 0;
    return introspect((uint32_t)args[0], (uint32_t)args[1], request, request_size, answer,
                      answer_size);
}

static const struct {
    const char *name;
    long (*run)(Process *process, const long args[6]);
} calls[] = {
    [CALL_EXIT] = { "exit", call_exit },
    [CALL_SLEEP] = { "sleep", call_sleep },
    [CALL_LOG] = { "log", call_log },
    [CALL_INTROSPECT] = { "introspect", call_introspect },
    [CALL_PROCESS_START] = { "process_start", call_process_start },
    [CALL_STREAM_OPEN] = { "stream_open", call_stream_open },
    [CALL_STREAM_CLOSE] = { "stream_close", call_stream_close },
    [CALL_STREAM_READ] = { "stream_read", call_stream_read },
    [CALL_STREAM_READ_FROM] = { "stream_read_from", call_stream_read_from },
    [CALL_STREAM_WRITE] = { "stream_write", call_stream_write },
    [CALL_STREAM_MOVE] = { "stream_move", call_stream_move },
    [CALL_PROCESS_REGISTER] = { "process_register", call_process_register },
    [CALL_GET_INHERITED] = { "get_inherited", call_get_inherited },
};

long call_handle(void *context, long number, const long args[6])
{
    Process *process = context;

    if (number < 0 || (unsigned long)number >= sizeof calls / sizeof calls[0] ||
        !calls[number].run) {
        process_crash(process, "unknown call %ld", number);
        return 0;
    }
    process->call = number;
    return calls[number].run(process, args);
}

bool process_memory_ok(Process *process, const void *p, size_t size, bool write)
{
    if (code_owns_memory(p, size, write))
        return true;
    process_crash(process, "bad address 0x%lx in call %ld (%s)", (unsigned long)p, process->call,
                  calls[process->call].name);
    return false;
}
