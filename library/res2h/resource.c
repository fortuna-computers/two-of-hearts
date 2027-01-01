/* res2h: what is handed between programs, and what works on anything that is open. */
#include "res2h.h"

#include "calls.h"
#include "resource-info.h"

Error res2h_get_inherited_stream(const char *label, Stream **stream)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_STREAM, (long)label, (long)stream, 0, 0, 0);
}

Error res2h_get_inherited_block(const char *label, Block **block)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_BLOCK, (long)label, (long)block, 0, 0, 0);
}

Error res2h_get_inherited_database(const char *label, Database **db)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_DATABASE, (long)label, (long)db, 0, 0, 0);
}

Error res2h_give(Handle *handle, const char *path)
{
    return (Error)kernel_call(CALL_RES_GIVE, (long)handle, (long)path, 0, 0, 0, 0);
}

static Res2hType type_of(ResourceType type)
{
    switch (type) {
    case RESOURCE_STREAM: return RES2H_STREAM;
    case RESOURCE_BLOCK:
    case RESOURCE_FILE: return RES2H_BLOCK;
    default: return RES2H_DATABASE;
    }
}

Error res2h_info(Handle *handle, Res2hInfo *info)
{
    ResourceInfo all = { .path = info->path, .path_size = info->path_size };
    Error e = (Error)kernel_call(CALL_RES_INFO, (long)handle, (long)&all, 0, 0, 0, 0);

    info->type = type_of(all.type);
    info->size = all.size;
    info->path_size = all.path_size;
    return e;
}

Error res2h_wait(Wait *waits, int count, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_RES_WAIT, (long)waits, count, (long)limit_ms, 0, 0, 0);
}

Error res2h_flush(Handle *handle, int *bad_line)
{
    return (Error)kernel_call(CALL_RES_FLUSH, (long)handle, (long)bad_line, 0, 0, 0, 0);
}

Error res2h_lock(Handle *handle, uint32_t limit_ms, bool *last_holder_died)
{
    return (Error)kernel_call(CALL_RES_LOCK, (long)handle, (long)limit_ms, (long)last_holder_died, 0, 0, 0);
}

Error res2h_unlock(Handle *handle)
{
    return (Error)kernel_call(CALL_RES_UNLOCK, (long)handle, 0, 0, 0, 0, 0);
}

const char *res2h_error_text(Error error)
{
    return error_text(error);
}
