/* The requests of the PC that are open, and the threads that carry them out. Only for pc-link.c,
 * and all but the threads' own work is called from its thread.
 * The messages: doc/internals/pc-link.md, "Requests" */
#ifndef REQUESTS_H
#define REQUESTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

#define REQUESTS_MAX 32 /* open at the same time */

/* The beginning of a request, as it arrives. Little-endian, as all numbers of the link. What
 * follows it is the request of introspection.h. */
typedef struct {
    uint32_t number; /* chosen by the PC; its answer has the same */
    uint32_t call;   /* of calls.h */
    uint32_t version, operation;
} RequestStart;

/* The beginning of an answer. What follows it is the struct that the operation answers. */
typedef struct {
    uint32_t number;
    uint32_t error; /* an Error */
} AnswerStart;

/* Once, before the others. finished is called from another thread, when there is an answer. */
void requests_init(void (*finished)(void));

/* Creates the threads, and puts the link in /proc, if programs can start already. */
void requests_start(void);

/* Copies a message, of at least sizeof(RequestStart) bytes. connection says whose it is. The
 * memory for it and its answer is taken here, and freed when the answer is sent or dropped.
 * ERROR_BAD_REQUEST if REQUESTS_MAX are open, ERROR_NO_MEMORY if there isn't enough. */
Error requests_add(uint32_t connection, const void *message, size_t size);

/* The link is lost: forgets those that no thread has begun, and all that the PC had (process_forget_all). */
void requests_forget(void);

/* Gives send each answer that is ready, until it returns false: then that one and the rest wait
 * for the next call. Those of other connections are dropped. */
void requests_send(uint32_t connection, bool (*send)(const void *answer, size_t size));

/* How many are open. */
unsigned requests_open(void);

#endif
