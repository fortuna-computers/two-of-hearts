#include "threads.h"

#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#define MAX_THREADS 40

#if CONFIG_TRY_ALONE
void threads_print_free(void)
{
    static TaskStatus_t threads[MAX_THREADS];
    const UBaseType_t count = uxTaskGetSystemState(threads, MAX_THREADS, NULL);
    printf("%u threads; free to run on any core:", (unsigned)count);
    for (UBaseType_t i = 0; i < count; i++)
        if (xTaskGetCoreID(threads[i].xHandle) == tskNO_AFFINITY)
            printf(" %s", threads[i].pcTaskName);
    printf("%s\n", count == 0 ? " UNKNOWN, there are too many" : "");
}
#endif

#if CONFIG_TRY_THREADS_ON_CORE_0
// esp_hosted has no option for the core of its threads, so the linker brings every new thread here
// (--wrap, in CMakeLists.txt).
#define DEFAULT_CORE 0

BaseType_t __real_xTaskCreatePinnedToCore(TaskFunction_t code, const char *name, uint32_t stack,
                                          void *arg, UBaseType_t priority, TaskHandle_t *handle,
                                          BaseType_t core);
TaskHandle_t __real_xTaskCreateStaticPinnedToCore(TaskFunction_t code, const char *name,
                                                  uint32_t stack, void *arg, UBaseType_t priority,
                                                  StackType_t *stack_memory, StaticTask_t *memory,
                                                  BaseType_t core);

static BaseType_t choose_core(BaseType_t core)
{
    return core == tskNO_AFFINITY ? DEFAULT_CORE : core;
}

BaseType_t __wrap_xTaskCreatePinnedToCore(TaskFunction_t code, const char *name, uint32_t stack,
                                          void *arg, UBaseType_t priority, TaskHandle_t *handle,
                                          BaseType_t core)
{
    return __real_xTaskCreatePinnedToCore(code, name, stack, arg, priority, handle, choose_core(core));
}

TaskHandle_t __wrap_xTaskCreateStaticPinnedToCore(TaskFunction_t code, const char *name,
                                                  uint32_t stack, void *arg, UBaseType_t priority,
                                                  StackType_t *stack_memory, StaticTask_t *memory,
                                                  BaseType_t core)
{
    return __real_xTaskCreateStaticPinnedToCore(code, name, stack, arg, priority, stack_memory, memory,
                                                choose_core(core));
}
#endif
