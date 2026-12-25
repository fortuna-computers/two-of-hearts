/* An IrqLock between the two cores, in both memories. The kernel's threads are all on core 0, but
 * the video's interrupts will be on core 1. */
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kernel.h"
#include "test.h"

#define TIMES 100000

typedef struct {
    IrqLock lock;
    int counter; /* not atomic: only the lock protects it */
} Shared;

static Thread *main_thread;
static atomic_int done;

static void add(void *arg)
{
    Shared *s = arg;

    for (int i = 0; i < TIMES; i++) {
        irq_lock(&s->lock);
        s->counter++;
        irq_unlock(&s->lock);
    }
    atomic_fetch_add(&done, 1);
    thread_wake(main_thread);
    vTaskDelete(NULL);
}

static void count_in(uint32_t memory)
{
    Shared *s = heap_caps_malloc(sizeof *s, memory);

    CHECK(s != NULL);
    if (!s)
        return;
    irq_lock_init(&s->lock);
    s->counter = 0;
    atomic_store(&done, 0);
    for (int core = 0; core < 2; core++) {
        BaseType_t created = xTaskCreatePinnedToCore(add, "add", 4096, s, 8, NULL, core);
        CHECK(created == pdPASS);
        if (created != pdPASS)
            test_end();
    }
    while (atomic_load(&done) < 2)
        thread_sleep(FOREVER);
    CHECK(s->counter == 2 * TIMES);
    heap_caps_free(s);
}

void kernel_main(void)
{
    main_thread = thread_self();
    count_in(MALLOC_CAP_INTERNAL);
    count_in(MALLOC_CAP_SPIRAM);
    test_end();
}
