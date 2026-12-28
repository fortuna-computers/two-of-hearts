#include "module.h"

/* The linker puts together what MODULE makes, and says where that begins and ends. */
extern ModuleInit *const __start_kernel_modules[], *const __stop_kernel_modules[];

void modules_init(void)
{
    for (ModuleInit *const *init = __start_kernel_modules; init < __stop_kernel_modules; init++)
        (*init)();
}
