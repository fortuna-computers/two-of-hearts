/* The Nano's locks. */
#ifndef PLATFORM_TYPES_H
#define PLATFORM_TYPES_H

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

typedef struct {
    StaticSemaphore_t mutex;
    _Atomic(TaskHandle_t) owner; /* NULL when free; kept only to catch misuse */
} Lock;

typedef struct {
    portMUX_TYPE spinlock;
} IrqLock;

#endif
