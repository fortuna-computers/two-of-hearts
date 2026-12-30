#include "resource-calls.h"

#include <assert.h>
#include <limits.h>
#include <string.h>

#include "calls.h"
#include "kernel.h"
#include "link-calls.h"
#include "packet.h"
#include "resolver/resource.h" /* NAME_SIZE */
#include "signatures.h"
#include "values.h"

/* The most that the results take: those of stream_read_from, and of db_keys_next. */
static_assert(LINK_RESULTS_MAX >= 4 + PC_DATA_MAX + 8 + 4 + SENDER_SIZE, "an answer must fit");
static_assert(LINK_RESULTS_MAX >= 4 + NAME_SIZE - 1 + 3 * 8 + 4 + 8, "a name must fit without a text");

long link_call_handle(const LinkCall *c)
{
    return (long)c->arguments[0].number;
}

/* ---- The table ---- */

static const struct {
    Error (*run)(const LinkCall *c);
    uint32_t call;
    /* The C type of each argument that is a number: h a handle, u 32 bits without a sign, s a size, w all
     * 64 bits, f a bool: 0 or 1. The others have a "-". */
    char types[SIGNATURE_MAX];
} functions[] = {
    { run_stream_open, CALL_STREAM_OPEN, "-uu" },
    { run_stream_close, CALL_STREAM_CLOSE, "h" },
    { run_stream_read, CALL_STREAM_READ, "hsu" },
    { run_stream_read_from, CALL_STREAM_READ_FROM, "hsu" },
    { run_stream_write, CALL_STREAM_WRITE, "h-u" },
    { run_stream_move, CALL_STREAM_MOVE, "hwu" },
    { run_block_open, CALL_BLOCK_OPEN, "-u" },
    { run_block_close, CALL_BLOCK_CLOSE, "h" },
    { run_block_read, CALL_BLOCK_READ, "hws" },
    { run_block_write, CALL_BLOCK_WRITE, "hw-" },
    { run_block_size, CALL_BLOCK_SIZE, "h" },
    { run_block_resize, CALL_BLOCK_RESIZE, "hw" },
    { run_db_open, CALL_DB_OPEN, "-uu" },
    { run_db_close, CALL_DB_CLOSE, "h" },
    { run_db_undo, CALL_DB_UNDO, "h" },
    { run_db_get_type, CALL_DB_GET_TYPE, "h-" },
    { run_db_get, CALL_DB_GET, "h-u" },
    { run_db_get_comment, CALL_DB_GET_COMMENT, "h-" },
    { run_db_set, CALL_DB_SET, "h-uw--" },
    { run_db_set_comment, CALL_DB_SET_COMMENT, "h-f-" },
    { run_db_remove, CALL_DB_REMOVE, "h-" },
    { run_db_move, CALL_DB_MOVE, "h-h-f" },
    { run_db_subscribe, CALL_DB_SUBSCRIBE, "h-" },
    { run_db_keys_start, CALL_DB_KEYS_START, "h-" },
    { run_db_keys_next, CALL_DB_KEYS_NEXT, "h" },
    { run_db_keys_enter, CALL_DB_KEYS_ENTER, "h" },
    { run_db_keys_end, CALL_DB_KEYS_END, "h" },
    { run_res_wait, CALL_RES_WAIT, "--u" },
    { run_res_flush, CALL_RES_FLUSH, "h" },
    { run_process_start, CALL_PROCESS_START, "------f" },
    { run_file_copy, CALL_FILE_COPY, "--f" },
    { run_file_move, CALL_FILE_MOVE, "--f" },
};

#define FUNCTIONS (sizeof functions / sizeof functions[0])

/* FUNCTIONS if there is none. */
static size_t find_function(uint32_t call)
{
    size_t i = 0;

    while (i < FUNCTIONS && functions[i].call != call)
        i++;
    return i;
}

/* Never missing for a call of the table above: the tests check it. */
static const Signature *find_signature(uint32_t call)
{
    const Signature *s = signatures;

    while (s->call && s->call != call)
        s++;
    return s;
}

bool resource_call_exists(uint32_t call)
{
    return find_function(call) < FUNCTIONS;
}

static bool fits(char type, int64_t number)
{
    switch (type) {
    case 'h':
        return number >= LONG_MIN && number <= LONG_MAX;
    case 'u':
        return number >= 0 && number <= UINT32_MAX;
    case 's':
        return number >= 0;
    case 'f':
        return number == 0 || number == 1;
    }
    return true;
}

static bool all_fit(const char *types, const LinkValue *values)
{
    for (; *types; types++, values++)
        if (!fits(*types, values->number))
            return false;
    return true;
}

Error resource_call_run(Process *process, uint32_t call, const void *arguments, size_t size, void *results,
                        size_t room, size_t *results_size)
{
    LinkValue given[SIGNATURE_MAX], answered[SIGNATURE_MAX];
    size_t row = find_function(call);
    size_t memory_size;
    void *memory = NULL;
    Error e = ERROR_BAD_REQUEST;

    *results_size = 0;
    if (row == FUNCTIONS)
        return ERROR_NOT_SUPPORTED;
    const Signature *signature = find_signature(call);
    if (!values_check(signature->arguments, arguments, size, &memory_size))
        return ERROR_BAD_REQUEST;
    if (memory_size > 0 && !(memory = mem_alloc(memory_size)))
        return ERROR_NO_MEMORY;
    values_read(signature->arguments, arguments, size, memory, given);
    if (all_fit(functions[row].types, given)) {
        memset(answered, 0, sizeof answered);
        e = functions[row].run(&(LinkCall){ .process = process, .arguments = given, .results = answered,
                                            .data = (char *)results + 4 });
        *results_size = values_write(signature->results, answered, results, room);
        if (*results_size == 0 && signature->results[0])
            kernel_crash("the results of %s don't fit in an answer", signature->name);
    }
    mem_free(memory);
    return e;
}
