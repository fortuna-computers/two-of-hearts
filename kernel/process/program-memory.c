#include "program-memory.h"

#include <string.h>

#include "platform_limits.h"

#define STEP 256 /* how much of a text is checked at once */

bool copy_in(ProcessThread *thread, void *to, const void *from, size_t size)
{
    int before = thread->held_count;

    if (!process_memory_ok(thread, from, size, false))
        return false;
    memcpy(to, from, size);
    memory_let_go(thread, before);
    return true;
}

bool copy_out(ProcessThread *thread, void *to, const void *from, size_t size)
{
    int before = thread->held_count;

    if (!process_memory_ok(thread, to, size, true))
        return false;
    memcpy(to, from, size);
    memory_let_go(thread, before);
    return true;
}

/* Looks for the end of a text, up to the next multiple of STEP, or only in this byte near the end of the
 * program's memory. Returns how many bytes it looked at, and with the end, how many come before it. 0 and
 * no end: it isn't the program's. */
static size_t look_for_end(ProcessThread *thread, const char *p, bool *end)
{
    int before = thread->held_count;
    size_t step = STEP - (uintptr_t)p % STEP;

    if (!memory_hold(thread, p, step, false))
        step = memory_hold(thread, p, 1, false) ? 1 : 0;
    const char *zero = step ? memchr(p, '\0', step) : NULL;
    memory_let_go(thread, before);
    *end = zero;
    return zero ? (size_t)(zero - p) : step;
}

/* With its zero. */
static Error measure_text(ProcessThread *thread, const char *text, size_t most, size_t *size)
{
    size_t length = 0;
    bool end = false;

    while (!end && length < most) {
        size_t step = look_for_end(thread, text + length, &end);

        if (step == 0 && !end) {
            process_memory_ok(thread, text + length, 1, false); /* ends the program */
            return ERROR_STOPPED;
        }
        length += step;
    }
    *size = length + 1;
    return length < most ? OK : ERROR_BAD_REQUEST;
}

/* In the same steps, since the text may go from one piece of the program's memory to the next. */
static bool copy_in_steps(ProcessThread *thread, char *to, const char *from, size_t size)
{
    while (size > 0) {
        size_t step = STEP - (uintptr_t)from % STEP;

        step = step < size ? step : size;
        if (!copy_in(thread, to, from, step))
            return false;
        to += step;
        from += step;
        size -= step;
    }
    return true;
}

char *copy_text_in(ProcessThread *thread, const char *text, size_t most, Error *error)
{
    size_t size;

    *error = measure_text(thread, text, most, &size);
    if (*error != OK)
        return NULL;
    char *copy = mem_alloc(size);
    if (!copy) {
        *error = ERROR_NO_MEMORY;
        return NULL;
    }
    if (!copy_in_steps(thread, copy, text, size)) { /* another thread closed the block that it is in */
        mem_free(copy);
        *error = ERROR_STOPPED;
        return NULL;
    }
    copy[size - 1] = '\0'; /* it may have changed */
    return copy;
}

char *copy_path_in(ProcessThread *thread, const char *path, Error *error)
{
    char *copy = copy_text_in(thread, path, ARGUMENTS_SIZE, error);

    if (!copy && *error == ERROR_BAD_REQUEST)
        *error = ERROR_FILE_BAD_NAME;
    return copy;
}
