/* The functions of the PC's calls for resources, one for each. Only for resource-calls.c, which has their table,
 * and the files calls-*.c. */
#ifndef LINK_CALLS_H
#define LINK_CALLS_H

#include "packet.h"
#include "process/calls-kernel.h"
#include "values.h"

#define LINK_RESULTS_MAX (PACKET_DATA_MAX - 8) /* the bytes for the results of an answer */

/* One that is being carried out. */
typedef struct {
    Process *process;
    const LinkValue *arguments;
    LinkValue *results; /* zeros at first */
    /* Where the results will be written, after their first 4 bytes, so what is made here needs no copy, or only
     * a small move. LINK_RESULTS_MAX - 4 bytes. A result may be in it if it is at its place or behind it, since
     * they are written in order. */
    char *data;
} LinkCall;

/* The first argument, of most. */
long link_call_handle(const LinkCall *c);

/* The arguments and results are those of signatures.c. The numbers fit the C types of the table. */
Error run_stream_open(const LinkCall *c);
Error run_stream_close(const LinkCall *c);
Error run_stream_read(const LinkCall *c);
Error run_stream_read_from(const LinkCall *c);
Error run_stream_write(const LinkCall *c);
Error run_stream_move(const LinkCall *c);
Error run_block_open(const LinkCall *c);
Error run_block_close(const LinkCall *c);
Error run_block_read(const LinkCall *c);
Error run_block_write(const LinkCall *c);
Error run_block_size(const LinkCall *c);
Error run_block_resize(const LinkCall *c);
Error run_db_open(const LinkCall *c);
Error run_db_close(const LinkCall *c);
Error run_db_undo(const LinkCall *c);
Error run_db_get_type(const LinkCall *c);
Error run_db_get(const LinkCall *c);
Error run_db_get_comment(const LinkCall *c);
Error run_db_set(const LinkCall *c);
Error run_db_set_comment(const LinkCall *c);
Error run_db_remove(const LinkCall *c);
Error run_db_move(const LinkCall *c);
Error run_db_subscribe(const LinkCall *c);
Error run_db_keys_start(const LinkCall *c);
Error run_db_keys_next(const LinkCall *c);
Error run_db_keys_enter(const LinkCall *c);
Error run_db_keys_end(const LinkCall *c);
Error run_res_wait(const LinkCall *c);
Error run_res_flush(const LinkCall *c);
Error run_process_start(const LinkCall *c);
Error run_file_copy(const LinkCall *c);
Error run_file_move(const LinkCall *c);

#endif
