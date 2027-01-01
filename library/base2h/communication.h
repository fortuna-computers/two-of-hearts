/* base2h: messages and shared memory between programs, and the name that a program is found by. Full description:
 * doc/developer/b2h-communication.md
 * The streams and blocks are created, opened and closed with res2h. Any thread may use these. */
#ifndef BASE2H_COMMUNICATION_H
#define BASE2H_COMMUNICATION_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Stream, Block */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* One message, all of it or nothing. */
Error b2h_message_send(Stream *messages, const void *from, size_t size, uint32_t limit_ms);

/* One message, and the number of the program that sent it, 0 if no program did. got and sender can be NULL.
 * ERROR_STREAM_MESSAGE_TOO_LONG: *got is its length, and it stays. */
Error b2h_message_receive(Stream *messages, void *to, size_t size, size_t *got, int *sender, uint32_t limit_ms);

/* Opens a block and maps it: memory is all its size bytes, until res2h_block_close. After an error nothing stays open,
 * *shared and *memory are NULL and *size is 0. */
Error b2h_memory_open(const char *path, unsigned how, Block **shared, void **memory, size_t *size);

/* Others find this program in /proc/<name>. */
Error b2h_process_register(const char *name);

/* The path of this program's own `shared`, such as "/proc/12/shared". */
const char *b2h_process_shared(void);

#pragma GCC visibility pop

#endif
