#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kernel.h"
#include "nano.h"
#include "platform.h"

/* All the kernel's threads; core 1 is the video's. */
#define CORE 0
/* Of the notifications and the thread-local pointers of a task: 0 is taken by IDF. */
#define OUR_INDEX 1
/* From 4 to 12, below IDF's own tasks. */
#define IDF_PRIORITY(priority) ((UBaseType_t)(priority) * 4)

struct Thread {
    StaticTask_t tcb;
    TaskHandle_t task;
    void (*run)(void *);
    void *arg;
    void *stack;
    Thread *next; /* in the list of ended threads */
};

static Thread *ended;
static portMUX_TYPE ended_lock = portMUX_INITIALIZER_UNLOCKED;

static void thread_free(Thread *t)
{
    heap_caps_free(t->stack);
    heap_caps_free(t);
}

/* A thread can't free the stack it runs on, so it leaves that to threads_free_ended. */
static _Noreturn void end(Thread *t)
{
    portENTER_CRITICAL(&ended_lock);
    t->next = ended;
    ended = t;
    portEXIT_CRITICAL(&ended_lock);
    for (;;)
        vTaskSuspend(NULL);
}

void threads_free_ended(void)
{
    portENTER_CRITICAL(&ended_lock);
    Thread *t = ended;
    ended = NULL;
    portEXIT_CRITICAL(&ended_lock);

    while (t) {
        Thread *next = t->next;
        /* It isn't running, since it shares its core with whoever runs this: IDF then deletes
         * it at once, and the memory can go. */
        vTaskDelete(t->task);
        thread_free(t);
        t = next;
    }
}

static void start(void *arg)
{
    Thread *t = arg;

    vTaskSetThreadLocalStoragePointer(NULL, OUR_INDEX, t);
    t->run(t->arg);
    end(t);
}

Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority)
{
    threads_free_ended();

    /* FreeRTOS wants the task's struct in the internal memory. */
    Thread *t = heap_caps_calloc(1, sizeof *t, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!t)
        return NULL;
    stack = (stack + 15) & ~(size_t)15;
    t->run = run;
    t->arg = arg;
    t->stack = mem_alloc(stack);
    if (!t->stack) {
        thread_free(t);
        return NULL;
    }
    /* Its return value comes too late: the thread may already be running, and even gone. */
    t->task = (TaskHandle_t)&t->tcb;
    xTaskCreateStaticPinnedToCore(start, name, stack, t, IDF_PRIORITY(priority), t->stack,
                                  &t->tcb, CORE);
    return t;
}

Thread *thread_self(void)
{
    return pvTaskGetThreadLocalStoragePointer(NULL, OUR_INDEX);
}

const char *running_thread_name(void)
{
    /* FreeRTOS has a current task even before it starts, but nobody runs in it. */
    return xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED ? "?" : pcTaskGetName(NULL);
}

bool thread_sleep(uint32_t ms)
{
    TickType_t ticks = ms;

    if (!thread_self())
        kernel_crash("thread_sleep called outside the kernel's threads");
    if (ms == FOREVER)
        ticks = portMAX_DELAY;
    else if (ms > 0) /* one more, since the current tick is already partly over */
        ticks = ms + 1;
    return ulTaskNotifyTakeIndexed(OUR_INDEX, pdTRUE, ticks) > 0;
}

void thread_wake(Thread *t)
{
    if (xPortInIsrContext()) {
        BaseType_t switch_now = pdFALSE;

        vTaskNotifyGiveIndexedFromISR(t->task, OUR_INDEX, &switch_now);
        portYIELD_FROM_ISR(switch_now);
    } else {
        xTaskNotifyGiveIndexed(t->task, OUR_INDEX);
    }
}
