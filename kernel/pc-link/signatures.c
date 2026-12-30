#include "signatures.h"

#include "calls.h"

const Signature signatures[] = {
    { CALL_STREAM_OPEN, "stream_open", "tnn", "n" },        /* path, how, limit > handle */
    { CALL_STREAM_CLOSE, "stream_close", "n", "" },         /* handle */
    { CALL_STREAM_READ, "stream_read", "nnn", "b" },        /* handle, size, limit > data */
    { CALL_STREAM_READ_FROM, "stream_read_from", "nnn", "bnt" }, /* the same > data, got, sender */
    { CALL_STREAM_WRITE, "stream_write", "nbn", "n" },      /* handle, data, limit > written */
    { CALL_STREAM_MOVE, "stream_move", "nnn", "n" },        /* handle, distance, from > position */
    { CALL_BLOCK_OPEN, "block_open", "tn", "n" },           /* path, how > handle */
    { CALL_BLOCK_CLOSE, "block_close", "n", "" },           /* handle */
    { CALL_BLOCK_READ, "block_read", "nnn", "b" },          /* handle, position, size > data */
    { CALL_BLOCK_WRITE, "block_write", "nnb", "n" },        /* handle, position, data > written */
    { CALL_BLOCK_SIZE, "block_size", "n", "n" },            /* handle > size */
    { CALL_BLOCK_RESIZE, "block_resize", "nn", "" },        /* handle, size */
    { CALL_DB_OPEN, "db_open", "tnn", "nn" },               /* path, how, limit > handle, bad_line */
    { CALL_DB_CLOSE, "db_close", "n", "" },                 /* handle */
    { CALL_DB_UNDO, "db_undo", "n", "" },                   /* handle */
    { CALL_DB_GET_TYPE, "db_get_type", "nt", "n" },         /* handle, key > type */
    { CALL_DB_GET, "db_get", "ntn", "ndtn" },               /* handle, key, type > number, decimal, text, needed */
    { CALL_DB_GET_COMMENT, "db_get_comment", "nt", "tn" },  /* handle, key > text, needed */
    { CALL_DB_SET, "db_set", "ntnndt", "" },                /* handle, key, type, number, decimal, text */
    { CALL_DB_SET_COMMENT, "db_set_comment", "ntnt", "" },  /* handle, key, 0 removes it, text */
    { CALL_DB_REMOVE, "db_remove", "nt", "" },              /* handle, key */
    { CALL_DB_MOVE, "db_move", "ntntn", "" },               /* handle, key, to, new key, replace */
    { CALL_DB_SUBSCRIBE, "db_subscribe", "nt", "n" },       /* handle, key > handle of a stream */
    { CALL_DB_KEYS_START, "db_keys_start", "nt", "n" },     /* handle, key > listing */
    { CALL_DB_KEYS_NEXT, "db_keys_next", "n", "tnndtn" },   /* listing > name, type, and as db_get */
    { CALL_DB_KEYS_ENTER, "db_keys_enter", "n", "n" },      /* listing > listing */
    { CALL_DB_KEYS_END, "db_keys_end", "n", "" },           /* listing */
    { CALL_RES_WAIT, "res_wait", "NNn", "N" },              /* handles, wanted, limit > ready */
    { CALL_RES_FLUSH, "res_flush", "n", "n" },              /* handle > bad_line */
    /* path, args, env, folder, labels, handles, ends_with_parent > number */
    { CALL_PROCESS_START, "process_start", "tTTtTNn", "n" },
    { CALL_FILE_COPY, "file_copy", "ttn", "" },             /* from, to, replace */
    { CALL_FILE_MOVE, "file_move", "ttn", "" },             /* from, to, replace */
    /* Not for resources: */
    { CALL_TEST_BEGIN, "test_begin", "nt", "tn" },          /* size, build > reason, address */
    { CALL_TEST_WRITE, "test_write", "nb", "" },            /* position, data */
    { CALL_TEST_RUN, "test_run", "t", "t" },                /* argument > reason */
    { CALL_RESTART_EMPTY, "restart_empty", "", "" },        /* no answer: the link ends */
    { CALL_START_REST, "start_rest", "", "t" },             /* > reason */
    { 0 },
};

const Signature *signature_find(uint32_t call)
{
    const Signature *s = signatures;

    while (s->call && s->call != call)
        s++;
    return s;
}
