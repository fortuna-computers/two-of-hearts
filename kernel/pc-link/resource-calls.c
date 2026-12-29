#include "resource-calls.h"

#include <assert.h>
#include <limits.h>
#include <string.h>

#include "calls.h"
#include "kernel.h"
#include "packet.h"
#include "signatures.h"
#include "values.h"

/* The most that the results take: those of stream_read_from. */
static_assert(PACKET_DATA_MAX - 8 >= 4 + PC_DATA_MAX + 8 + 4 + SENDER_SIZE, "an answer must fit");

/* One that is being carried out. */
typedef struct {
    Process *process;
    const LinkValue *arguments;
    LinkValue *results; /* zeros at first */
    void *data;         /* PC_DATA_MAX bytes, for what is read. It is a result, so it needs no copy */
} Call;

static long handle_of(const Call *c)
{
    return (long)c->arguments[0].number;
}

static size_t size_to_read(int64_t wanted)
{
    return wanted < PC_DATA_MAX ? (size_t)wanted : PC_DATA_MAX;
}

/* ---- Streams ---- */

static Error run_stream_open(const Call *c)
{
    const LinkValue *a = c->arguments;
    long handle;
    Error e = process_stream_open(c->process, a[0].text, (unsigned)a[1].number, (uint32_t)a[2].number,
                                  &handle);

    c->results[0].number = handle;
    return e;
}

static Error run_stream_close(const Call *c)
{
    return process_close(c->process, handle_of(c), HANDLE_STREAM);
}

/* Fills in the data. sender can be NULL. */
static Error read_stream(const Call *c, size_t *got, char *sender)
{
    const LinkValue *a = c->arguments;
    const StreamReadFrom r = { .to = c->data, .size = size_to_read(a[1].number), .sender = sender,
                               .sender_size = sender ? SENDER_SIZE : 0, .limit_ms = (uint32_t)a[2].number };
    Error e = process_stream_read(c->process, handle_of(c), &r, got);

    c->results[0].data.at = c->data;
    c->results[0].data.size = e == ERROR_STREAM_MESSAGE_TOO_LONG ? 0 : *got; /* there it is the length */
    return e;
}

static Error run_stream_read(const Call *c)
{
    size_t got;

    return read_stream(c, &got, NULL);
}

static Error run_stream_read_from(const Call *c)
{
    /* In the answer too, but behind all that values_write puts before it. */
    char *sender = (char *)c->data + PC_DATA_MAX + 8 + 4;
    size_t got;

    sender[0] = '\0';
    Error e = read_stream(c, &got, sender);
    c->results[1].number = (int64_t)got;
    c->results[2].text = sender;
    return e;
}

static Error run_stream_write(const Call *c)
{
    const LinkValue *a = c->arguments;
    size_t written;
    Error e = process_stream_write(c->process, handle_of(c), a[1].data.at, a[1].data.size, &written,
                                   (uint32_t)a[2].number);

    c->results[0].number = (int64_t)written;
    return e;
}

static Error run_stream_move(const Call *c)
{
    const LinkValue *a = c->arguments;
    uint64_t position = 0;
    Error e = process_stream_move(c->process, handle_of(c), a[1].number, (MoveFrom)a[2].number, &position);

    c->results[0].number = (int64_t)position;
    return e;
}

/* ---- Blocks ---- */

static Error run_block_open(const Call *c)
{
    long handle;
    Error e = process_block_open(c->process, c->arguments[0].text, (unsigned)c->arguments[1].number, &handle);

    c->results[0].number = handle;
    return e;
}

static Error run_block_close(const Call *c)
{
    return process_close(c->process, handle_of(c), HANDLE_BLOCK);
}

static Error run_block_read(const Call *c)
{
    const LinkValue *a = c->arguments;

    c->results[0].data.at = c->data;
    return process_block_read(c->process, handle_of(c), (uint64_t)a[1].number, c->data,
                              size_to_read(a[2].number), &c->results[0].data.size);
}

static Error run_block_write(const Call *c)
{
    const LinkValue *a = c->arguments;
    size_t written;
    Error e = process_block_write(c->process, handle_of(c), (uint64_t)a[1].number, a[2].data.at,
                                  a[2].data.size, &written);

    c->results[0].number = (int64_t)written;
    return e;
}

static Error run_block_size(const Call *c)
{
    uint64_t size;
    Error e = process_block_size(c->process, handle_of(c), &size);

    c->results[0].number = (int64_t)size;
    return e;
}

static Error run_block_resize(const Call *c)
{
    return process_block_resize(c->process, handle_of(c), (uint64_t)c->arguments[1].number);
}

/* ---- The table ---- */

static const struct {
    Error (*run)(const Call *c);
    uint32_t call;
    /* The C type of each argument that is a number: h a handle, u 32 bits without a sign, s a size, w all
     * 64 bits. The others have a "-". */
    char types[4];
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
        e = functions[row].run(&(Call){ .process = process, .arguments = given, .results = answered,
                                        .data = (char *)results + 4 });
        *results_size = values_write(signature->results, answered, results, room);
        if (*results_size == 0 && signature->results[0])
            kernel_crash("the results of %s don't fit in an answer", signature->name);
    }
    mem_free(memory);
    return e;
}
