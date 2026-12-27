#include <stdatomic.h>
#include <string.h>

#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_private/systimer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/systimer_ll.h"
#include "kernel.h"
#include "nano.h"
#include "platform.h"

/* All the kernel's threads; core 1 is the video's. */
#define CORE 0
/* Of the notifications and the thread-local pointers of a task: 0 is taken by IDF. */
#define OUR_INDEX 1
/* From 4 to 12, below IDF's own tasks. */
#define IDF_PRIORITY(priority) ((UBaseType_t)(priority) * 4)
/* Below each stack, never used in normal running: after a stack overflow the crash code goes on
 * using the same stack, about 1.1 KB more, which would damage the heap that kshell then reads. */
#define SPARE 2048

struct Thread {
    StaticTask_t tcb;
    TaskHandle_t task;
    void (*run)(void *);
    void *arg;
    uint8_t *memory; /* the spare, then the stack */
    void *stack;
    size_t stack_size; /* without the spare, so that an overflow is still seen */
    int priority;
    _Atomic(Thread *) next; /* in one of the two lists */
};

/* A crash may stop a thread in the middle of a change, so each one is a single store, and the
 * lists are always whole. */
static _Atomic(Thread *) living, ended;
static portMUX_TYPE lists_lock = portMUX_INITIALIZER_UNLOCKED;

static void add(_Atomic(Thread *) *list, Thread *t)
{
    atomic_store(&t->next, atomic_load(list));
    atomic_store(list, t);
}

static void remove_living(Thread *t)
{
    _Atomic(Thread *) *link = &living;

    while (atomic_load(link) != t)
        link = &atomic_load(link)->next;
    atomic_store(link, atomic_load(&t->next));
}

static void thread_free(Thread *t)
{
    heap_caps_free(t->memory);
    heap_caps_free(t);
}

/* A thread can't free the stack it runs on, so it leaves that to threads_free_ended. */
static _Noreturn void end(Thread *t)
{
    portENTER_CRITICAL(&lists_lock);
    remove_living(t);
    add(&ended, t);
    portEXIT_CRITICAL(&lists_lock);
    for (;;)
        vTaskSuspend(NULL);
}

void threads_free_ended(void)
{
    portENTER_CRITICAL(&lists_lock);
    Thread *t = atomic_load(&ended);
    atomic_store(&ended, NULL);
    portEXIT_CRITICAL(&lists_lock);

    while (t) {
        Thread *next = atomic_load(&t->next);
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
    t->memory = mem_alloc(SPARE + stack);
    if (!t->memory) {
        thread_free(t);
        return NULL;
    }
    t->stack = t->memory + SPARE;
    t->stack_size = stack;
    t->priority = priority;
    /* Its return value comes too late: the thread may already be running, and even gone. */
    t->task = (TaskHandle_t)&t->tcb;
    portENTER_CRITICAL(&lists_lock);
    add(&living, t);
    portEXIT_CRITICAL(&lists_lock);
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

/* ---- Looking inside ---- */

/* IDF has it (esp_system/panic.c), but in no header. */
void esp_panic_handler_disable_timg_wdts(void);

static atomic_bool frozen;

bool threads_frozen(void)
{
    return atomic_load(&frozen);
}

void threads_freeze(void)
{
    /* First of all, so that no other thread of this core runs again. */
    (void)portSET_INTERRUPT_MASK_FROM_ISR();
    if (atomic_exchange(&frozen, true))
        return;
    esp_panic_handler_disable_timg_wdts(); /* or the interrupts' watchdog would restart it */
    /* The counter of time_now_us stops when a core does, unless told not to. */
    for (uint32_t core = 0; core < 2; core++)
        systimer_ll_counter_can_stall_by_cpu(&SYSTIMER, SYSTIMER_COUNTER_ESPTIMER, core, false);
    esp_cpu_stall(!esp_cpu_get_core_id());
}

static Thread *find(_Atomic(Thread *) *list, TaskHandle_t task)
{
    Thread *t = atomic_load(list);

    while (t && t->task != task)
        t = atomic_load(&t->next);
    return t;
}

/* The most it has ever used: FreeRTOS fills new stacks with this byte. */
static size_t stack_used(const Thread *t)
{
    const volatile uint8_t *stack = t->stack;
    size_t unused = 0;

    while (unused < t->stack_size && stack[unused] == 0xa5)
        unused++;
    return t->stack_size - unused;
}

/* Only our threads, without FreeRTOS, whose functions take its lock. */
static size_t list_living(ThreadInfo *list, size_t size)
{
    size_t count = 0;

    for (const Thread *t = atomic_load(&living); t; t = atomic_load(&t->next), count++) {
        if (count >= size)
            continue;
        list[count] = (ThreadInfo){
            .thread = t,
            .priority = t->priority,
            .cpu_us = CPU_TIME_UNKNOWN,
            .stack = t->stack_size,
            .stack_used = stack_used(t),
        };
        strlcpy(list[count].name, pcTaskGetName(t->task), sizeof list[count].name);
    }
    return count;
}

static void describe(const TaskStatus_t *task, const Thread *t, ThreadInfo *info)
{
    *info = (ThreadInfo){ .thread = t, .cpu_us = task->ulRunTimeCounter };
    strlcpy(info->name, task->pcTaskName, sizeof info->name);
    if (t) { /* FreeRTOS doesn't tell the size of a stack: only ours is known */
        info->priority = t->priority;
        info->stack = t->stack_size;
        info->stack_used = t->stack_size - task->usStackHighWaterMark;
    }
}

/* IDF's threads too. */
size_t threads_list(ThreadInfo *list, size_t size)
{
    if (threads_frozen())
        return list_living(list, size);

    UBaseType_t room = uxTaskGetNumberOfTasks() + 4; /* some may come meanwhile */
    TaskStatus_t *tasks = mem_alloc(room * sizeof *tasks);
    size_t count = 0;

    /* The kernel's threads share this core, so none can end and be freed before it resumes. */
    vTaskSuspendAll();
    UBaseType_t found = tasks ? uxTaskGetSystemState(tasks, room, NULL) : 0;
    for (UBaseType_t i = 0; i < found; i++) {
        if (find(&ended, tasks[i].xHandle)) /* it has ended, but FreeRTOS still has it */
            continue;
        if (count < size)
            describe(&tasks[i], find(&living, tasks[i].xHandle), &list[count]);
        count++;
    }
    if (found == 0) /* no memory: better ours than none */
        count = list_living(list, size);
    xTaskResumeAll();
    mem_free(tasks);
    return count;
}
