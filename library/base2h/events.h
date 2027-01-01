/* base2h: a stream of input events, one message each, for keyboard.c and mouse.c. */
#ifndef BASE2H_EVENTS_H
#define BASE2H_EVENTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../res2h/res2h.h"

typedef struct {
    Stream *stream;
    Database *clock; /* for the limit of a read that leaves messages out */
} Events;

/* Fills `event` from a message, which ends with no zero. False: not understood. */
typedef bool EventReader(const char *text, size_t size, void *event);

/* After OK, events_close must follow. */
Error events_open(const char *path, Events *events);

/* The next message that `understand` takes; the others are left out. */
Error events_read(Events *events, EventReader *understand, void *event, uint32_t limit_ms);

void events_close(Events *events);

#endif
