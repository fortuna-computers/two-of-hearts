/* The numbers of the kernel calls; programs include this file too. Each one is described in
 * doc/internals/calls.md, and test/pc/calls.sh compares both. Never reuse a number. */
#ifndef CALLS_H
#define CALLS_H

#include <stddef.h>
#include <stdint.h>

enum {
    CALL_EXIT = 1,
    CALL_SLEEP = 2,
    CALL_LOG = 3,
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
