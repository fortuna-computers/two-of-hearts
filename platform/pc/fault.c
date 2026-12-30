#include <execinfo.h>
#include <signal.h>
#include <stdint.h>
#include <ucontext.h>

#include "kernel.h"
#include "pc.h"

uintptr_t interrupted_instruction(const void *context)
{
#if defined(__aarch64__)
    return ((const ucontext_t *)context)->uc_mcontext.pc;
#elif defined(__x86_64__)
    return (uintptr_t)((const ucontext_t *)context)->uc_mcontext.gregs[REG_RIP];
#else
    (void)context;
    return 0;
#endif
}

static uintptr_t stack_pointer(const ucontext_t *context)
{
#if defined(__aarch64__)
    return context->uc_mcontext.sp;
#elif defined(__x86_64__)
    return (uintptr_t)context->uc_mcontext.gregs[REG_RSP];
#else
    (void)context;
    return 0;
#endif
}

/* Each processor tells in its own way whether it was writing. */
static void read_access(const ucontext_t *context, Fault *fault)
{
#if defined(__aarch64__)
    const unsigned char *record = context->uc_mcontext.__reserved;
    const unsigned char *end = record + sizeof context->uc_mcontext.__reserved;

    while (record + sizeof(struct esr_context) <= end) {
        const struct _aarch64_ctx *head = (const struct _aarch64_ctx *)record;

        if (head->magic == ESR_MAGIC) {
            bool write = ((const struct esr_context *)record)->esr & (1 << 6);
            fault->access = write ? ACCESS_WRITE : ACCESS_READ;
        }
        if (head->magic == ESR_MAGIC || head->size == 0)
            return;
        record += head->size;
    }
#elif defined(__x86_64__)
    fault->access = context->uc_mcontext.gregs[REG_ERR] & 2 ? ACCESS_WRITE : ACCESS_READ;
#else
    (void)context;
    (void)fault;
#endif
}

static void on_fault(int signal, siginfo_t *info, void *context)
{
    uintptr_t address = (uintptr_t)info->si_addr;
    Fault fault = { .signal = signal, .address = address,
                    .instruction = interrupted_instruction(context),
                    .stack = stack_pointer(context),
                    .from_linux = signal == SIGSEGV && info->si_code == SI_KERNEL };

    read_access(context, &fault);
    code_fault(&fault);
    switch (signal) {
    case SIGFPE:
        kernel_crash("arithmetic fault at 0x%lx", (unsigned long)address);
    case SIGILL:
    case SIGTRAP: /* what GCC puts where the code must never arrive, on ARM */
        kernel_crash("invalid instruction at 0x%lx", (unsigned long)address);
    default:
        kernel_crash("memory fault at 0x%lx", (unsigned long)address);
    }
}

void fault_stack_set(void *stack, size_t size)
{
    stack_t s = {
        .ss_sp = stack,
        .ss_size = size,
        .ss_flags = stack ? 0 : SS_DISABLE,
    };

    sigaltstack(&s, NULL);
}

void fault_init(void)
{
    static const int signals[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP };
    /* Large, since the window may have to work on it (window_work_crashed). */
    static char main_stack[1024 * 1024];
    /* NODEFER: a fault inside the handler comes back here, and kernel_crash ends it. */
    struct sigaction action = {
        .sa_sigaction = on_fault,
        .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER,
    };
    void *unused[1];

    /* Its function would run on the stack of the fault. */
    sigaddset(&action.sa_mask, INTERRUPT_SIGNAL);
    fault_stack_set(main_stack, sizeof main_stack);
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++)
        sigaction(signals[i], &action, NULL);

    /* The first call loads a library, which isn't safe inside a handler. */
    backtrace(unused, 1);
}
