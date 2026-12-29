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
    { 0 },
};
