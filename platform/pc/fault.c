#include <execinfo.h>
#include <signal.h>
#include <stdint.h>

#include "kernel.h"
#include "pc.h"

static void on_fault(int signal, siginfo_t *info, void *context)
{
    uintptr_t address = (uintptr_t)info->si_addr;

    (void)context;
    switch (signal) {
    case SIGFPE:
        kernel_crash("arithmetic fault at 0x%lx", (unsigned long)address);
    case SIGILL:
        kernel_crash("invalid instruction at 0x%lx", (unsigned long)address);
    default:
        kernel_crash("memory fault at 0x%lx", (unsigned long)address);
    }
}

void fault_stack_set(void *stack)
{
    stack_t s = {
        .ss_sp = stack,
        .ss_size = FAULT_STACK_SIZE,
        .ss_flags = stack ? 0 : SS_DISABLE,
    };

    sigaltstack(&s, NULL);
}

void fault_init(void)
{
    static const int signals[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL };
    static char main_stack[FAULT_STACK_SIZE];
    /* NODEFER: a fault inside the handler comes back here, and kernel_crash ends it. */
    struct sigaction action = {
        .sa_sigaction = on_fault,
        .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER,
    };
    void *unused[1];

    fault_stack_set(main_stack);
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++)
        sigaction(signals[i], &action, NULL);

    /* The first call loads a library, which isn't safe inside a handler. */
    backtrace(unused, 1);
}
