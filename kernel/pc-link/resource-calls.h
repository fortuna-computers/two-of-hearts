/* The PC's calls for resources: from the arguments of a request to the results of its answer. Only for
 * requests.c, and the tests. */
#ifndef RESOURCE_CALLS_H
#define RESOURCE_CALLS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "process/calls-kernel.h"

/* Does the PC have this call, besides introspect? */
bool resource_call_exists(uint32_t call);

/* Carries it out for this process. room: at least PACKET_DATA_MAX without the start of an answer.
 * *results_size is 0 if it wasn't carried out: ERROR_BAD_REQUEST for arguments that aren't those of the
 * signature, or a number that doesn't fit its C type; ERROR_NO_MEMORY; ERROR_NOT_SUPPORTED: there is no such
 * call. Otherwise all the results are there, also with an error. */
Error resource_call_run(Process *process, uint32_t call, const void *arguments, size_t size, void *results,
                        size_t room, size_t *results_size);

#endif
