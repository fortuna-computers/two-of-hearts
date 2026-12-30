/* The kernel's side of the gate: what each numbered call does. */
#include "calls.h"

#include "introspection.h"
#include "log.h"
#include "process_internal.h"
#include "program-memory.h"

static long call_exit(ProcessThread *thread, const long args[6])
{
    process_finish(thread->process, (int)args[0]);
    return 0;
}

static long call_log(ProcessThread *thread, const long args[6])
{
    const char *text = (const char *)args[0];
    size_t size = (size_t)args[1];

    if (!process_memory_ok(thread, text, size, false))
        return 0;
    /* One byte more than fits is enough for the log to see that it must cut. */
    int length = size > LOG_LINE_MAX ? LOG_LINE_MAX + 1 : (int)size;
    log_info(thread->process->name, "%.*s", length, text);
    return 0;
}

static long call_introspect(ProcessThread *thread, const long args[6])
{
    const void *request = (const void *)args[2];
    size_t request_size = (size_t)args[3];
    void *answer = (void *)args[4];
    size_t answer_size = (size_t)args[5];

    if (!process_memory_ok(thread, request, request_size, false) ||
        !process_memory_ok(thread, answer, answer_size, true))
        return 0;
    return introspect((uint32_t)args[0], (uint32_t)args[1], request, request_size, answer,
                      answer_size);
}

static long call_memory_more(ProcessThread *thread, const long args[6])
{
    void *address = NULL;
    size_t size = 0;
    Error e = process_memory_more(thread->process, &address, &size);

    /* If one is bad, the program ends, and with it the piece. */
    if (copy_out(thread, (void **)args[0], &address, sizeof address))
        copy_out(thread, (size_t *)args[1], &size, sizeof size);
    return e;
}

static const struct {
    const char *name;
    long (*run)(ProcessThread *thread, const long args[6]);
} calls[] = {
    [CALL_EXIT] = { "exit", call_exit },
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
    [CALL_DB_OPEN] = { "db_open", call_db_open },
    [CALL_DB_CLOSE] = { "db_close", call_db_close },
    [CALL_DB_UNDO] = { "db_undo", call_db_undo },
    [CALL_DB_GET_TYPE] = { "db_get_type", call_db_get_type },
    [CALL_DB_GET] = { "db_get", call_db_get },
    [CALL_DB_GET_COMMENT] = { "db_get_comment", call_db_get_comment },
    [CALL_DB_SET] = { "db_set", call_db_set },
    [CALL_DB_SET_COMMENT] = { "db_set_comment", call_db_set_comment },
    [CALL_DB_REMOVE] = { "db_remove", call_db_remove },
    [CALL_DB_MOVE] = { "db_move", call_db_move },
    [CALL_DB_SUBSCRIBE] = { "db_subscribe", call_db_subscribe },
    [CALL_DB_KEYS_START] = { "db_keys_start", call_db_keys_start },
    [CALL_DB_KEYS_NEXT] = { "db_keys_next", call_db_keys_next },
    [CALL_DB_KEYS_ENTER] = { "db_keys_enter", call_db_keys_enter },
    [CALL_DB_KEYS_END] = { "db_keys_end", call_db_keys_end },
    [CALL_BLOCK_OPEN] = { "block_open", call_block_open },
    [CALL_BLOCK_CLOSE] = { "block_close", call_block_close },
    [CALL_BLOCK_READ] = { "block_read", call_block_read },
    [CALL_BLOCK_WRITE] = { "block_write", call_block_write },
    [CALL_BLOCK_SIZE] = { "block_size", call_block_size },
    [CALL_BLOCK_RESIZE] = { "block_resize", call_block_resize },
    [CALL_BLOCK_MAP] = { "block_map", call_block_map },
    [CALL_RES_WAIT] = { "res_wait", call_res_wait },
    [CALL_RES_FLUSH] = { "res_flush", call_res_flush },
    [CALL_RES_LOCK] = { "res_lock", call_res_lock },
    [CALL_RES_UNLOCK] = { "res_unlock", call_res_unlock },
    [CALL_RES_INFO] = { "res_info", call_res_info },
    [CALL_BLOCK_FROM_STREAM] = { "block_from_stream", call_block_from_stream },
    [CALL_MEMORY_MORE] = { "memory_more", call_memory_more },
    [CALL_THREAD_START] = { "thread_start", call_thread_start },
    [CALL_THREAD_NUMBER] = { "thread_number", call_thread_number },
    [CALL_PROCESS_REPLACE] = { "process_replace", call_process_replace },
    [CALL_FILE_COPY] = { "file_copy", call_file_copy },
    [CALL_FILE_MOVE] = { "file_move", call_file_move },
};

long call_handle(void *context, long number, const long args[6])
{
    ProcessThread *thread = context;

    if (number < 0 || (unsigned long)number >= sizeof calls / sizeof calls[0] ||
        !calls[number].run) {
        process_crash(thread, "unknown call %ld", number);
        return 0;
    }
    thread->call = number;
    long result = calls[number].run(thread, args);
    memory_let_go(thread, 0);
    return result;
}

Error error_for_program(Error e)
{
    return e == ERROR_STOPPED ? ERROR_GONE : e;
}

bool process_memory_ok(ProcessThread *thread, const void *p, size_t size, bool write)
{
    if (memory_hold(thread, p, size, write))
        return true;
    process_crash(thread, "bad address 0x%lx in call %ld (%s)", (unsigned long)p, thread->call,
                  calls[thread->call].name);
    return false;
}
