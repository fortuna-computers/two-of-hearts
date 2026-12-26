/* The kernel's side of the gate: what each numbered call does. */
#include "calls.h"

#include "log.h"
#include "program_internal.h"

static long call_exit(Program *program, const long args[6])
{
    program_finish(program, (int)args[0]);
    return 0;
}

static long call_sleep(Program *program, const long args[6])
{
    uint32_t ms = (uint32_t)args[0];
    uint64_t now = time_now_us(), end = now + (uint64_t)ms * 1000;

    while (!atomic_load(&program->ending) && (ms == FOREVER || now < end)) {
        thread_sleep(ms == FOREVER ? FOREVER : (uint32_t)((end - now + 999) / 1000));
        now = time_now_us();
    }
    return 0;
}

static long call_log(Program *program, const long args[6])
{
    const char *text = (const char *)args[0];
    size_t size = (size_t)args[1];

    if (!program_memory_ok(program, text, size, false))
        return 0;
    /* One byte more than fits is enough for the log to see that it must cut. */
    int length = size > LOG_LINE_MAX ? LOG_LINE_MAX + 1 : (int)size;
    log_info(program->name, "%.*s", length, text);
    return 0;
}

static const struct {
    const char *name;
    long (*run)(Program *program, const long args[6]);
} calls[] = {
    [CALL_EXIT] = { "exit", call_exit },
    [CALL_SLEEP] = { "sleep", call_sleep },
    [CALL_LOG] = { "log", call_log },
};

long call_handle(void *context, long number, const long args[6])
{
    Program *program = context;

    if (number < 0 || (unsigned long)number >= sizeof calls / sizeof calls[0] ||
        !calls[number].run) {
        program_crash(program, "unknown call %ld", number);
        return 0;
    }
    program->call = number;
    return calls[number].run(program, args);
}

bool program_memory_ok(Program *program, const void *p, size_t size, bool write)
{
    if (code_owns_memory(p, size, write))
        return true;
    program_crash(program, "bad address 0x%lx in call %ld (%s)", (unsigned long)p, program->call,
                  calls[program->call].name);
    return false;
}
