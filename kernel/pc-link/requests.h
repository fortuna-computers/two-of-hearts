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
 * follows it are the arguments of its signature (signatures.h), or an IntrospectStart. */
typedef struct {
    uint32_t number; /* chosen by the PC; its answer has the same */
    uint32_t call;   /* of calls.h */
} RequestStart;

/* Only of the call introspect. What follows it is the request of introspection.h. */
typedef struct {
    uint32_t version, operation;
} IntrospectStart;

/* The beginning of an answer. What follows it are the results of the signature, or the struct that the
 * operation of introspect answers. */
typedef struct {
    uint32_t number;
    uint32_t error; /* an Error */
} AnswerStart;

/* Once, before the others. finished is called from another thread, when there is an answer. */
void requests_init(void (*finished)(void));

/* Creates the first threads, and puts the link in /proc, if programs can start already. */
void requests_start(void);

/* Puts the link in /proc, if it isn't there and programs can start. Until then the PC's calls for resources
 * are ERROR_NOT_SUPPORTED. From any thread. */
void requests_add_to_proc(void);

/* Copies a message, of at least sizeof(RequestStart) bytes. connection says whose it is. The
 * memory for it and its answer is taken here, and freed when the answer is sent or dropped.
 * ERROR_BAD_REQUEST if REQUESTS_MAX are open, ERROR_NO_MEMORY if there isn't enough. ERROR_NOTHING_NOW: there is
 * no room now because some are still of a PC that is gone; try again when one has finished. */
Error requests_add(uint32_t connection, const void *message, size_t size);

/* The link is lost: forgets those that no thread has begun, ends the waits of the others, and has one of the
 * threads close and end all that the PC had (process_forget_all). Doesn't wait for it, but the next PC's
 * calls for resources do. */
void requests_forget(void);

/* Gives send each answer that is ready, until it returns false: then that one and the rest wait
 * for the next call. Those of other connections are dropped. */
void requests_send(uint32_t connection, bool (*send)(const void *answer, size_t size));

/* How many are open. */
unsigned requests_open(void);

/* How many threads there are to carry them out. */
unsigned requests_threads(void);

#endif
