#include "program-memory.h"

#include <string.h>

#include "platform_limits.h"

#define STEP 256 /* how much of a text is checked at once */

bool copy_in(Process *process, void *to, const void *from, size_t size)
{
    if (!process_memory_ok(process, from, size, false))
        return false;
    memcpy(to, from, size);
    return true;
}

bool copy_out(Process *process, void *to, const void *from, size_t size)
{
    if (!process_memory_ok(process, to, size, true))
        return false;
    memcpy(to, from, size);
    return true;
}

/* How many bytes from here on may be read: up to the next multiple of STEP, or only this one near
 * the end of the program's memory. 0: it isn't the program's. */
static size_t readable(const char *p)
{
    size_t step = STEP - (uintptr_t)p % STEP;

    return code_owns_memory(p, step, false) ? step : code_owns_memory(p, 1, false);
}

char *copy_text_in(Process *process, const char *text, size_t most, Error *error)
{
    size_t length = 0;
    const char *end = NULL;

    while (!end) {
        size_t step = length < most ? readable(text + length) : 0;

        if (step == 0) {
            *error = length < most ? ERROR_STOPPED : ERROR_BAD_REQUEST;
            if (length < most)
                process_memory_ok(process, text + length, 1, false); /* ends the program */
            return NULL;
        }
        end = memchr(text + length, '\0', step);
        length = end ? (size_t)(end - text) : length + step;
    }
    if (length >= most) {
        *error = ERROR_BAD_REQUEST;
        return NULL;
    }
    char *copy = mem_alloc(length + 1);
    if (!copy) {
        *error = ERROR_NO_MEMORY;
        return NULL;
    }
    memcpy(copy, text, length);
    copy[length] = '\0'; /* it may have changed */
    return copy;
}

char *copy_path_in(Process *process, const char *path, Error *error)
{
    char *copy = copy_text_in(process, path, ARGUMENTS_SIZE, error);

    if (!copy && *error == ERROR_BAD_REQUEST)
        *error = ERROR_FILE_BAD_NAME;
    return copy;
}
