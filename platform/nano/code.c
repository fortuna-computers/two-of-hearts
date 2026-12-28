/* Running programs. The changes of stack are in gate.S, the loading in load.c. */
#include <stddef.h>
#include <string.h>

#include "esp_private/hw_stack_guard.h"
#include "gate.h"
#include "kernel.h"
#include "nano.h"
#include "riscv/csr.h"
#include "riscv/rvruntime-frames.h"

_Static_assert(offsetof(Thread, tcb) == 0, "gate.S");
_Static_assert(offsetof(Thread, program) == THREAD_PROGRAM, "gate.h");
_Static_assert(offsetof(Thread, program.own) == OWN_STACK, "gate.h");
_Static_assert(offsetof(Thread, program.program) == PROGRAM_STACK, "gate.h");
_Static_assert(offsetof(Thread, program.kernel) == KERNEL_STACK, "gate.h");
_Static_assert(offsetof(Thread, program.own_sp) == OWN_SP, "gate.h");
_Static_assert(offsetof(Thread, program.own_tp) == OWN_TP, "gate.h");
_Static_assert(offsetof(Thread, program.program_sp) == PROGRAM_SP, "gate.h");
_Static_assert(offsetof(Thread, program.handler) == HANDLER, "gate.h");
_Static_assert(offsetof(Thread, program.context) == CONTEXT, "gate.h");
_Static_assert(offsetof(Thread, program.in_program) == IN_PROGRAM, "gate.h");
_Static_assert(offsetof(Thread, program.stopping) == STOPPING, "gate.h");
_Static_assert(offsetof(Thread, program.way_out) == WAY_OUT, "gate.h");
_Static_assert(((sizeof(RvCoprocSaveArea) + 15) & ~15u) == SAVE_AREA, "gate.h");

/* gate.S */
int program_call(int (*entry)(Gate *), Gate *gate);
long program_gate(long number, long a, long b, long c, long d, long e, long f);

/* FreeRTOS has it (port.c), but in no header: the save area of a coprocessor's registers. */
RvCoprocSaveArea *pxPortGetCoprocArea(StaticTask_t *task, bool allocate, int coproc);

/* The lowest part of a program's stack, which isn't the program's: for its registers after an
 * overflow (5.1c2). */
#define RESERVE 1024
#define PROGRAM_STACK_MIN 1024

/* FreeRTOS checks it at each switch, in the lowest bytes of the stack. */
static void fill_lowest(const StackLimits *stack)
{
    memset((void *)stack->low, STACK_FILL, 16);
}

/* All but the end of the program's part, which program_call sets. */
static void prepare_stacks(Thread *t)
{
    ProgramState *p = &t->program;

    /* FreeRTOS takes the save areas from the bottom of the stack that a task has when it first
     * needs each. While the program runs that could be any of its stacks, so all are taken now. */
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    for (int i = 0; i < SOC_CPU_COPROC_NUM; i++)
        pxPortGetCoprocArea(&t->tcb, true, i);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);

    p->own = (StackLimits){ (uintptr_t)t->tcb.pxDummy6, (uintptr_t)t->tcb.pxDummy8 };
    p->program.low = (p->own.low + RESERVE + 127) / 128 * 128;
    p->kernel.low = (uintptr_t)p->code->kernel_stack + SPARE;
    p->kernel.high = p->kernel.low + KERNEL_STACK_SIZE;
    if ((uintptr_t)__builtin_frame_address(0) < p->program.low + PROGRAM_STACK_MIN)
        kernel_crash("code_run: the stack of thread %s is too small", running_thread_name());
    fill_lowest(&p->program);
    fill_lowest(&p->kernel);
}

void code_run(Code *code, GateHandler *handler, void *context, CodeEnd *end)
{
    Thread *t = thread_self();

    if (!t)
        kernel_crash("code_run called outside the kernel's threads");

    ProgramState *p = &t->program;
    if (p->code)
        kernel_crash("code_run called by the program's own call to the kernel");
    *end = (CodeEnd){ 0 };
    if (atomic_exchange(&p->stopping, false)) {
        end->reason = CODE_STOPPED;
        return;
    }

    p->code = code;
    p->handler = handler;
    p->context = context;
    prepare_stacks(t);
    if (setjmp(p->way_out) == 0) {
        end->result = program_call(code->entry, program_gate);
        end->reason = CODE_FINISHED;
    } else { /* gate.S came with interrupts masked and the guard off */
        esp_hw_stack_guard_monitor_start();
        RV_SET_CSR(mstatus, MSTATUS_MIE);
        end->reason = CODE_STOPPED;
    }
    p->code = NULL;

    /* The stop came as the program was returning. */
    if (atomic_exchange(&p->stopping, false))
        *end = (CodeEnd){ .reason = CODE_STOPPED };
}

size_t code_kernel_stack_used(const Code *code)
{
    const uint8_t *stack = code->kernel_stack + SPARE;
    size_t unused = 0;

    while (unused < KERNEL_STACK_SIZE && stack[unused] == STACK_FILL)
        unused++;
    return KERNEL_STACK_SIZE - unused;
}

/* ---- The program's memory ---- */

static bool inside(uintptr_t p, size_t size, uintptr_t start, uintptr_t end)
{
    return p >= start && p <= end && size <= end - p;
}

/* The variables that only the loader fills in. */
static bool touches_read_only(const Code *code, uintptr_t p, size_t size)
{
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];
        uintptr_t start = code->base + s->p_vaddr;

        if (s->p_type == PT_GNU_RELRO && p < start + s->p_memsz && p + size > start)
            return true;
    }
    return false;
}

bool code_owns_memory(const void *pointer, size_t size, bool write)
{
    const Thread *t = thread_self();
    uintptr_t p = (uintptr_t)pointer;

    if (!t || !t->program.code)
        kernel_crash("code_owns_memory called outside code_run");
    if (size == 0 ||
        inside(p, size, t->program.program.low, t->program.program.high - SAVE_AREA))
        return true;

    const Code *code = t->program.code;
    for (size_t i = 0; i < code->count; i++) {
        const ElfSegment *s = &code->segments[i];
        uintptr_t start = code->base + s->p_vaddr;

        if (s->p_type == PT_LOAD && (s->p_flags & (write ? PF_W : PF_R)) &&
            inside(p, size, start, start + s->p_memsz))
            return !write || !touches_read_only(code, p, size);
    }
    return false;
}

/* ---- Stopping and pausing: until 5.1c3, only a stop by the program's own thread ---- */

static _Noreturn void refuse(const char *call)
{
    kernel_crash("%s: the Nano can't do it yet", call);
}

/* In a call to the kernel, whose gate then doesn't go back to the program. */
void code_stop(Thread *t)
{
    if (t != thread_self())
        refuse("code_stop on another thread");
    atomic_store(&t->program.stopping, true);
    thread_wake(t);
}

void code_pause(Thread *t)
{
    (void)t;
    refuse("code_pause");
}

void code_resume(Thread *t)
{
    (void)t;
    refuse("code_resume");
}
