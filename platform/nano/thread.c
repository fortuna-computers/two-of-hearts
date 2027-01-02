#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_private/freertos_idf_additions_priv.h"
#include "esp_private/systimer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/freertos_debug.h"
#include "freertos/task.h"
#include "hal/systimer_ll.h"
#include "kernel.h"
#include "nano.h"
#include "platform.h"

/* All the kernel's threads; core 1 is the video's. */
#define CORE 0
/* Of the notifications and the thread-local pointers of a task: 0 is taken by IDF. */
#define OUR_INDEX 1
/* All above FreeRTOS's idle task, which has 0, and below IDF's own tasks. */
static const UBaseType_t idf_priorities[] = {
    [PRIORITY_PROGRAM_LOW] = 1, [PRIORITY_PROGRAM_NORMAL] = 2, [PRIORITY_PROGRAM_HIGH] = 3,
    [PRIORITY_LOW] = 4,         [PRIORITY_NORMAL] = 8,         [PRIORITY_HIGH] = 12,
};

/* A crash may stop a thread in the middle of a change, so each one is a single store, and the
 * lists are always whole. */
static _Atomic(Thread *) living, ended;
static portMUX_TYPE lists_lock = portMUX_INITIALIZER_UNLOCKED;
static unsigned lookers; /* while there are any, no thread is freed. lists_lock covers it */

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

static void free_program_stack(const ProgramStack *stack)
{
    if (!stack->given)
        mem_free(stack->memory);
}

static void thread_free(Thread *t)
{
    heap_caps_free(t->memory);
    free_program_stack(&t->program_stack);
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
    Thread *t = NULL;

    portENTER_CRITICAL(&lists_lock);
    if (lookers == 0) { /* otherwise they stay for the next time */
        t = atomic_load(&ended);
        atomic_store(&ended, NULL);
    }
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

Thread *IRAM_ATTR threads_find(bool (*wanted)(const Thread *))
{
    Thread *t = atomic_load(&living);

    while (t && !wanted(t))
        t = atomic_load(&t->next);
    return t;
}

static void start(void *arg)
{
    Thread *t = arg;

    vTaskSetThreadLocalStoragePointer(NULL, OUR_INDEX, t);
    t->run(t->arg);
    end(t);
}

Thread *thread_create_with(const char *name, void (*run)(void *), void *arg, size_t stack, int priority,
                           ProgramStack program_stack)
{
    threads_free_ended();

    /* FreeRTOS wants the task's struct in the internal memory. */
    Thread *t = heap_caps_calloc(1, sizeof *t, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!t) {
        free_program_stack(&program_stack);
        return NULL;
    }
    t->program_stack = program_stack;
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
    atomic_store(&t->priority, priority);
    /* Its return value comes too late: the thread may already be running, and even gone. */
    t->task = (TaskHandle_t)&t->tcb;
    portENTER_CRITICAL(&lists_lock);
    add(&living, t);
    portEXIT_CRITICAL(&lists_lock);
    xTaskCreateStaticPinnedToCore(start, name, stack, t, idf_priorities[priority], t->stack,
                                  &t->tcb, CORE);
    return t;
}

Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority)
{
    return thread_create_with(name, run, arg, stack, priority, (ProgramStack){ 0 });
}

/* If it holds a lock that a more important thread waits for, it keeps that one's until it unlocks. */
void thread_set_priority(Thread *t, int priority)
{
    atomic_store(&t->priority, priority);
    vTaskPrioritySet(t->task, idf_priorities[priority]);
}

Thread *thread_self(void)
{
    return pvTaskGetThreadLocalStoragePointer(NULL, OUR_INDEX);
}

const char *thread_own_name(void)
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
    sound_silence_crashed();
}

static Thread *find(_Atomic(Thread *) *list, TaskHandle_t task)
{
    Thread *t = atomic_load(list);

    while (t && t->task != task)
        t = atomic_load(&t->next);
    return t;
}

static size_t used_between(const volatile uint8_t *p, const volatile uint8_t *end)
{
    while (p < end && *p == STACK_FILL)
        p++;
    return (size_t)(end - p);
}

/* Of a further thread of a program, that of the program. Otherwise the thread's own.
 *
 * The most it has ever used. At the bottom FreeRTOS may have put what it saves of the
 * coprocessors, and then moves the start in its struct; while a program runs, gate.S changes that
 * struct, and own is what it was. */
static void describe_stack(const Thread *t, ThreadInfo *info)
{
    const StackLimits limits = t->program_stack.limits;

    if (limits.low) {
        info->stack = limits.high - limits.low;
        info->stack_used = used_between((const uint8_t *)limits.low, (const uint8_t *)limits.high);
    } else {
        info->stack = t->stack_size;
        info->stack_used = used_between(t->program.code ? (const uint8_t *)t->program.own.low
                                                        : (const uint8_t *)t->tcb.pxDummy6,
                                        (const uint8_t *)t->stack + t->stack_size);
    }
}

/* One of ours, without FreeRTOS, whose functions take its lock. */
static void describe_ours(const Thread *t, ThreadInfo *info)
{
    *info = (ThreadInfo){
        .thread = t,
        .priority = atomic_load(&t->priority),
        .cpu_us = CPU_TIME_UNKNOWN,
    };
    describe_stack(t, info);
    strlcpy(info->name, pcTaskGetName(t->task), sizeof info->name);
}

/* Only our threads. */
static size_t list_living(ThreadInfo *list, size_t size)
{
    size_t count = 0;

    for (const Thread *t = atomic_load(&living); t; t = atomic_load(&t->next), count++)
        if (count < size)
            describe_ours(t, &list[count]);
    return count;
}

/* Looking at the threads while they run. Not with the scheduler suspended: core 1's interrupt may wake
 * one of them meanwhile, and FreeRTOS would put it in core 1's list of those to resume, which nobody
 * ever looks at, so it would never run again. Nor with uxTaskGetSystemState, which measures all the
 * stacks with FreeRTOS's lock held: for those 4 ms core 1 waits for the lock, and the video loses its
 * interrupts. */
static void begin_look(void)
{
    portENTER_CRITICAL(&lists_lock);
    lookers++;
    portEXIT_CRITICAL(&lists_lock);
}

static void end_look(void)
{
    portENTER_CRITICAL(&lists_lock);
    lookers--;
    portEXIT_CRITICAL(&lists_lock);
}

/* Until end_look its memory stays, and FreeRTOS's task too, also if it ends. */
static const Thread *find_safely(_Atomic(Thread *) *list, TaskHandle_t task)
{
    portENTER_CRITICAL(&lists_lock);
    const Thread *t = find(list, task);
    portEXIT_CRITICAL(&lists_lock);
    return t;
}

/* What FreeRTOS knows of a task, IDF's too. A copy, since those may end at any moment. */
typedef struct {
    TaskHandle_t task;
    uint64_t cpu_us;
    char name[configMAX_TASK_NAME_LEN];
} Found;

static void read_task(TaskHandle_t task, Found *f)
{
    TaskStatus_t status;

    vTaskGetInfo(task, &status, pdFALSE, eReady); /* the state isn't used, so any will do */
    f->task = task;
    f->cpu_us = status.ulRunTimeCounter;
    strlcpy(f->name, status.pcTaskName, sizeof f->name);
}

/* Short, with FreeRTOS's lock: core 1 may be waiting for it. */
static size_t find_tasks(Found *found, size_t room)
{
    TaskIterator_t next = { 0 };
    size_t count = 0;

    prvTakeKernelLock();
    while (count < room && xTaskGetNext(&next) != -1)
        if (next.pxTaskHandle)
            read_task(next.pxTaskHandle, &found[count++]);
    prvReleaseKernelLock();
    return count;
}

static void describe(const Found *f, const Thread *t, ThreadInfo *info)
{
    *info = (ThreadInfo){ .thread = t, .cpu_us = f->cpu_us };
    strlcpy(info->name, f->name, sizeof info->name);
    if (t) { /* FreeRTOS doesn't tell the size of a stack: only ours is known */
        info->priority = atomic_load(&t->priority);
        describe_stack(t, info);
    }
}

/* IDF's threads too. */
size_t threads_list(ThreadInfo *list, size_t size)
{
    if (threads_frozen())
        return list_living(list, size);

    size_t room = uxTaskGetNumberOfTasks() + 4; /* some may come meanwhile */
    Found *tasks = mem_alloc(room * sizeof *tasks);
    size_t count = 0;

    begin_look();
    size_t found = tasks ? find_tasks(tasks, room) : 0;
    for (size_t i = 0; i < found; i++) {
        const Thread *t = find_safely(&living, tasks[i].task);
        if (!t && find_safely(&ended, tasks[i].task)) /* it has ended, but FreeRTOS still has it */
            continue;
        if (count < size)
            describe(&tasks[i], t, &list[count]);
        count++;
    }
    /* Without memory better ours than none. If one ends meanwhile, others may be missing. */
    if (found == 0)
        count = list_living(list, size);
    end_look();
    mem_free(tasks);
    return count;
}

static const Thread *find_living(const Thread *wanted)
{
    const Thread *t = atomic_load(&living);

    while (t && t != wanted)
        t = atomic_load(&t->next);
    return t;
}

bool thread_info(const Thread *wanted, ThreadInfo *info)
{
    Found found;

    if (threads_frozen()) {
        const Thread *t = find_living(wanted);
        if (t)
            describe_ours(t, info);
        return t;
    }

    begin_look();
    portENTER_CRITICAL(&lists_lock);
    const Thread *t = find_living(wanted);
    portEXIT_CRITICAL(&lists_lock);
    if (t) {
        read_task(t->task, &found);
        describe(&found, t, info);
    }
    end_look();
    return t;
}
