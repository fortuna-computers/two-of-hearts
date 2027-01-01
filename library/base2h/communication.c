/* base2h: messages, shared memory and the program's name. */
#include "communication.h"

#include <stdlib.h>

#include "calls.h"
#include "own.h"
#include "waiting.h"

Error b2h_message_send(Stream *messages, const void *from, size_t size, uint32_t limit_ms)
{
    return res2h_stream_write(messages, from, size, NULL, limit_ms);
}

Error b2h_message_receive(Stream *messages, void *to, size_t size, size_t *got, int *sender, uint32_t limit_ms)
{
    char text[SENDER_SIZE] = "";
    Error e = res2h_stream_read_from(messages, to, size, got, text, sizeof text, limit_ms);

    if (sender)
        *sender = atoi(text); /* a program's sender is its number; "" gives 0 */
    return e;
}

Error b2h_memory_open(const char *path, unsigned how, Block **shared, void **memory, size_t *size)
{
    uint64_t bytes = 0;
    Error e = res2h_block_open(path, how, shared);

    *memory = NULL;
    *size = 0;
    if (e != OK) {
        *shared = NULL;
        return e;
    }
    e = res2h_block_size(*shared, &bytes);
    if (e == OK)
        e = res2h_block_map(*shared, memory);
    if (e != OK) {
        res2h_block_close(*shared);
        *shared = NULL;
        *memory = NULL;
        return e;
    }
    *size = (size_t)bytes; /* what is mapped fits in memory */
    return OK;
}

Error b2h_process_register(const char *name)
{
    return name ? process_register(name) : ERROR_BAD_REQUEST;
}

const char *b2h_process_shared(void)
{
    static char path[PROC_PATH_SIZE];

    library_lock();
    if (!path[0])
        proc_path(path, process_own()->number, "/shared");
    library_unlock();
    return path;
}
