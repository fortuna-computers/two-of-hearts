/* The calls that a module of the kernel makes for its own Process (process_add_module), as a program makes
 * them: the same handles and the same answers, but with the kernel's memory, which isn't checked. The calls of
 * the programs are made with these. How each behaves: doc/internals/calls.md
 * What only makes sense in a program isn't here: block_map, block_from_stream, locks, res_info, inheriting,
 * giving (res_give) and taking what was given.
 * process_start is process_start_from. */
#ifndef CALLS_KERNEL_H
#define CALLS_KERNEL_H

#include "database.h"
#include "handles.h" /* Process */
#include "stream.h"
#include "wait.h"

/* The one with this number. It then stays in memory until process_leave, even if it ends. NULL if there is
 * none. */
Process *process_use(int number);
void process_leave(Process *process);

/* The number of one that process_use gave, for process_start_from. */
int process_number(const Process *process);

/* After an error, *handle is 0, and *written, *got and *bad_line are what was done until then. None of them can
 * be NULL. */

Error process_close(Process *process, long handle, HandleType type);

Error process_stream_open(Process *process, const char *path, unsigned how, uint32_t limit_ms,
                          long *handle);
/* got of r isn't used. */
Error process_stream_read(Process *process, long handle, const StreamReadFrom *r, size_t *got);
Error process_stream_write(Process *process, long handle, const void *from, size_t size,
                           size_t *written, uint32_t limit_ms);
/* *position only after OK. */
Error process_stream_move(Process *process, long handle, int64_t distance, MoveFrom from,
                          uint64_t *position);

Error process_block_open(Process *process, const char *path, unsigned how, long *handle);
Error process_block_read(Process *process, long handle, uint64_t position, void *to, size_t size,
                         size_t *got);
Error process_block_write(Process *process, long handle, uint64_t position, const void *from,
                          size_t size, size_t *written);
Error process_block_size(Process *process, long handle, uint64_t *size);
Error process_block_resize(Process *process, long handle, uint64_t size);

Error process_db_open(Process *process, const char *path, unsigned how, uint32_t limit_ms,
                      long *handle, int *bad_line);
Error process_db_undo(Process *process, long handle);
/* *type only after OK. */
Error process_db_get_type(Process *process, long handle, const char *key, DbType *type);
/* value->type says which type is asked for: DB_BOOL, DB_INT, DB_DECIMAL, or DB_TEXT, which goes to value->text,
 * of text_size bytes. *needed: of a text, with its zero; 0: there is none. */
Error process_db_get(Process *process, long handle, const char *key, DbValue *value, size_t *needed);
Error process_db_get_comment(Process *process, long handle, const char *key, char *text, size_t size,
                             size_t *needed);
/* A list or an object is empty. */
Error process_db_set(Process *process, long handle, const char *key, const DbValue *value);
/* text NULL: removes it. */
Error process_db_set_comment(Process *process, long handle, const char *key, const char *text);
Error process_db_remove(Process *process, long handle, const char *key);
Error process_db_move(Process *process, long from, const char *key, long to, const char *new_key,
                      bool replace);
/* The handle is of a stream. */
Error process_db_subscribe(Process *process, long handle, const char *key, long *changes);
/* The handle is of a listing, HANDLE_KEYS. */
Error process_db_keys_start(Process *process, long handle, const char *inside, long *keys);
Error process_db_keys_next(Process *process, long keys, char *name, size_t size, DbValue *value);
Error process_db_keys_enter(Process *process, long keys, long *inside);

/* count: from 0 to WAIT_MOST. Fills in `ready` of each. */
Error process_res_wait(Process *process, Wait *waits, int count, uint32_t limit_ms);
Error process_res_flush(Process *process, long handle, int *bad_line);

/* In /proc/12/jobs of this process while they run. process_forget_all cancels them. */
Error process_file_copy(Process *process, const char *from, const char *to, bool replace);
Error process_file_move(Process *process, const char *from, const char *to, bool replace);

#endif
