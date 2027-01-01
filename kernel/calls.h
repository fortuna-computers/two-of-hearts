/* The numbers of the kernel calls; programs include this file too. Each one is described in
 * doc/internals/calls.md, and test/pc/calls.sh compares both. Never reuse a number: 2 was
 * sleep, and 3 was log. */
#ifndef CALLS_H
#define CALLS_H

#include <stddef.h>
#include <stdint.h>

enum {
    CALL_EXIT = 1,
    CALL_INTROSPECT = 4,
    CALL_PROCESS_START = 5,
    CALL_STREAM_OPEN = 6,
    CALL_STREAM_CLOSE = 7,
    CALL_STREAM_READ = 8,
    CALL_STREAM_READ_FROM = 9,
    CALL_STREAM_WRITE = 10,
    CALL_STREAM_MOVE = 11,
    CALL_PROCESS_REGISTER = 12,
    CALL_GET_INHERITED = 13,
    CALL_DB_OPEN = 14,
    CALL_DB_CLOSE = 15,
    CALL_DB_UNDO = 16,
    CALL_DB_GET_TYPE = 17,
    CALL_DB_GET = 18,
    CALL_DB_GET_COMMENT = 19,
    CALL_DB_SET = 20,
    CALL_DB_SET_COMMENT = 21,
    CALL_DB_REMOVE = 22,
    CALL_DB_MOVE = 23,
    CALL_DB_SUBSCRIBE = 24,
    CALL_DB_KEYS_START = 25,
    CALL_DB_KEYS_NEXT = 26,
    CALL_DB_KEYS_ENTER = 27,
    CALL_DB_KEYS_END = 28,
    CALL_BLOCK_OPEN = 29,
    CALL_BLOCK_CLOSE = 30,
    CALL_BLOCK_READ = 31,
    CALL_BLOCK_WRITE = 32,
    CALL_BLOCK_SIZE = 33,
    CALL_BLOCK_RESIZE = 34,
    CALL_BLOCK_MAP = 35,
    CALL_RES_WAIT = 36,
    CALL_RES_FLUSH = 37,
    CALL_RES_LOCK = 38,
    CALL_RES_UNLOCK = 39,
    CALL_RES_INFO = 40,
    CALL_BLOCK_FROM_STREAM = 41,
    CALL_MEMORY_MORE = 42,
    CALL_THREAD_START = 43,
    CALL_THREAD_NUMBER = 44,
    CALL_PROCESS_REPLACE = 45,
    CALL_FILE_COPY = 46,
    CALL_FILE_MOVE = 47,
    CALL_PROCESS_ON_SIGNAL = 48,
    CALL_RES_GIVE = 49,
};

/* What a handle is of. Call 13 gets one of the first three. */
typedef enum { HANDLE_STREAM = 1, HANDLE_BLOCK, HANDLE_DATABASE, HANDLE_KEYS } HandleType;

/* What call 9 gets besides the stream: more than the gate carries. */
typedef struct {
    size_t size;
    void *to;
    size_t *got;
    char *sender;
    size_t sender_size;
    uint32_t limit_ms;
} StreamReadFrom;

#endif
