/* Running programs. The changes of stack are in gate.S, the loading in load.c. */
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_private/hw_stack_guard.h"
#include "gate.h"
#include "hal/assist_debug_hal.h"
#include "kernel.h"
#include "nano.h"
#include "platform_limits.h"
#include "riscv/csr.h"
#include "riscv/csr_hwlp.h"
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
_Static_assert(offsetof(Thread, program.pausing) == PAUSING, "gate.h");
_Static_assert(offsetof(Thread, program.crash_overflow) == CRASH_OVERFLOW, "gate.h");
_Static_assert(offsetof(Thread, program.asked) == ASKED, "gate.h");
_Static_assert(offsetof(Thread, program.interrupted) == INTERRUPTED, "gate.h");
_Static_assert(offsetof(Thread, program.crash_instruction) == CRASH_INSTRUCTION, "gate.h");
_Static_assert(offsetof(Thread, program.result) == RESULT, "gate.h");
_Static_assert(offsetof(Thread, program.way_out) == WAY_OUT, "gate.h");
_Static_assert(((sizeof(RvCoprocSaveArea) + 15) & ~15u) == SAVE_AREA, "gate.h");

/* With memory protection, what traps.S and gate.S keep of a program: the registers that they need
 * for themselves, while the kernel runs, and what a call is about. IDF saves the others. */
typedef struct {
    uintptr_t sp, pc, gp, tp, t0, t1;
    uintptr_t kernel_tp;
    uint32_t areas[3]; /* start of its code, of its variables, their end */
    long result;
    long args[6];
    uintptr_t s0;
    const GivenAreas *given;
    uintptr_t unused[3];
    uintptr_t no_caller, ra; /* where the crash report looks for the functions: the list ends here */
} Registers;

_Static_assert(offsetof(Registers, sp) == REGISTER_SP, "gate.h");
_Static_assert(offsetof(Registers, pc) == REGISTER_PC, "gate.h");
_Static_assert(offsetof(Registers, gp) == REGISTER_GP, "gate.h");
_Static_assert(offsetof(Registers, tp) == REGISTER_TP, "gate.h");
_Static_assert(offsetof(Registers, t0) == REGISTER_T0, "gate.h");
_Static_assert(offsetof(Registers, t1) == REGISTER_T1, "gate.h");
_Static_assert(offsetof(Registers, kernel_tp) == REGISTER_KERNEL_TP, "gate.h");
_Static_assert(offsetof(Registers, areas) == REGISTER_AREAS, "gate.h");
_Static_assert(offsetof(Registers, result) == REGISTER_RESULT, "gate.h");
_Static_assert(offsetof(Registers, args) == REGISTER_ARGS, "gate.h");
_Static_assert(offsetof(Registers, s0) == REGISTER_S0, "gate.h");
_Static_assert(offsetof(Registers, given) == REGISTER_GIVEN, "gate.h");
_Static_assert(offsetof(GivenAreas, rules) == GIVEN_AREAS_RULES, "gate.h");
_Static_assert(offsetof(GivenAreas, first_stack) == GIVEN_AREAS_FIRST_STACK, "gate.h");
_Static_assert(offsetof(Registers, ra) == REGISTER_RA, "gate.h");
_Static_assert(sizeof(Registers) == REGISTERS_SIZE, "gate.h");

/* With memory protection, what the program had when its function interrupted it: all that a function may
 * change. It is in the program's own stack, right above what the function uses. */
typedef struct {
    uint32_t floats[20], fcsr; /* program_interrupt writes and reads them */
    RvHWLPSaveArea loops;
    uintptr_t pc, sp, ra, t[7], a[8];
} __attribute__((aligned(16))) InterruptFrame;

_Static_assert(offsetof(InterruptFrame, floats) == FRAME_FLOATS, "gate.h");
_Static_assert(offsetof(InterruptFrame, fcsr) == FRAME_FCSR, "gate.h");
_Static_assert(offsetof(InterruptFrame, loops) == FRAME_LOOPS, "gate.h");
_Static_assert(offsetof(InterruptFrame, ra) == FRAME_RA, "gate.h");
_Static_assert(offsetof(InterruptFrame, t) == FRAME_T, "gate.h");
_Static_assert(offsetof(InterruptFrame, a) == FRAME_A, "gate.h");
_Static_assert(sizeof(InterruptFrame) == FRAME_SIZE, "gate.h");

/* gate.S, and traps.S with memory protection */
int program_call(uintptr_t function, uintptr_t first, uintptr_t second);
long program_gate(long number, long a, long b, long c, long d, long e, long f);
/* Called from there. */
void wait_paused(void);
bool interrupt_after_call(Thread *t);
int end_interrupt(Thread *t);
/* Never called: only places to go on. */
void leave_program_stopped(void);
void leave_program_crashed(void);
void return_to_user(void);
void program_interrupt(void);

/* FreeRTOS has it (port.c), but in no header: the save area of a coprocessor's registers. */
RvCoprocSaveArea *pxPortGetCoprocArea(StaticTask_t *task, bool allocate, int coproc);

/* The lowest part of a program's stack, which isn't the program's: for its registers after an
 * overflow, and for the code that then takes it out. */
#define RESERVE 1024
#define PROGRAM_STACK_MIN 1024

/* The own stack of a further thread: the part for the program's calls, and what else is in use then. */
_Static_assert(THREAD_KERNEL_STACK_SIZE >= KERNEL_STACK_SIZE + 4096, "platform_limits.h");

/* Between code_run and the next part of the stack, the program's or that for its calls: for write_start, for program_call, and for
 * an interrupt that comes before the program is entered. */
#define CODE_RUN_SPACE 1024

/* The same in the first thread, whose own stack is also the program's. After the program is over the kernel goes
 * on in it, and a call of another thread may still write to a variable that the program had there. */
#define FIRST_RUN_SPACE 3072

/* Taken from the address that a call returns to, it gives one inside the instruction that called. */
#define CALL_LENGTH 2

/* FreeRTOS checks it at each switch, in the lowest bytes of the stack. */
static void fill_lowest(const StackLimits *stack)
{
    memset((void *)stack->low, STACK_FILL, 16);
}

static Registers *IRAM_ATTR registers_of(const ProgramState *p)
{
    return (Registers *)(p->kernel.high - SAVE_AREA - sizeof(Registers));
}

/* Where the call that the program is in, or its last one, returns to. */
static uintptr_t *return_address(const ProgramState *p)
{
    return PROTECT_PROGRAMS ? &registers_of(p)->ra
                            : (uintptr_t *)(p->kernel.high - SAVE_AREA - CALL_FRAME_SIZE + CALL_FRAME_RA);
}

/* All but kernel_tp, which program_call sets. */
static void prepare_registers(const ProgramState *p, uintptr_t function)
{
    *registers_of(p) = (Registers){
        .sp = p->program_sp,
        .pc = function,
        .areas = { p->code->start >> PMP_SHIFT, p->code->variables >> PMP_SHIFT,
                   p->code->end >> PMP_SHIFT },
        .given = &p->code->given_areas,
    };
}

/* Another thread of the program may go on in the middle of either change, and an area whose end is 0 is
 * empty. */
static void open_first_stack(GivenAreas *areas, const StackLimits *stack)
{
    areas->first_stack[0] = stack->low >> PMP_SHIFT;
    atomic_signal_fence(memory_order_release);
    areas->first_stack[1] = stack->high >> PMP_SHIFT;
}

static void close_first_stack(GivenAreas *areas)
{
    areas->first_stack[1] = 0;
    atomic_signal_fence(memory_order_release);
    areas->first_stack[0] = 0;
}

/* sp: code_run's. A part of the thread's own stack is the program's, and its calls have another. */
static void divide_first(ProgramState *p, uintptr_t sp)
{
    p->lowest = p->own.low;
    p->program.low = (p->own.low + RESERVE + 127) / 128 * 128;
    p->program.high = (sp - FIRST_RUN_SPACE) / 128 * 128;
    p->kernel.low = (uintptr_t)p->code->kernel_stack + SPARE;
    p->kernel.high = p->kernel.low + KERNEL_STACK_SIZE;
    open_first_stack(&p->code->given_areas, &p->program);
}

/* The program has a stack apart, and a part of the thread's own is for its calls. */
static void divide_further(ProgramState *p, const ProgramStack *stack, uintptr_t sp)
{
    p->lowest = (uintptr_t)stack->memory;
    p->program = stack->limits;
    p->kernel.low = p->own.low;
    p->kernel.high = (sp - CODE_RUN_SPACE) / 128 * 128;
    if (p->kernel.high < p->kernel.low + KERNEL_STACK_SIZE)
        kernel_crash("code_run: the own stack of thread %s is too small", thread_own_name());
}

/* sp: code_run's. Returns where the start_size bytes that the program finds in its stack are, or
 * NULL if none. */
static void *prepare_stacks(Thread *t, Code *code, uintptr_t function, uintptr_t sp, size_t start_size)
{
    ProgramState *p = &t->program;

    /* FreeRTOS takes the save areas from the bottom of the stack that a task has when it first
     * needs each. While the program runs that could be any of its stacks, so all are taken now. */
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    for (int i = 0; i < SOC_CPU_COPROC_NUM; i++)
        pxPortGetCoprocArea(&t->tcb, true, i);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);

    p->own = (StackLimits){ (uintptr_t)t->tcb.pxDummy6, (uintptr_t)t->tcb.pxDummy8 };
    /* Only now: another thread may be measuring this one's stack (thread.c), and with code it uses own. */
    atomic_signal_fence(memory_order_release);
    p->code = code;
    if (t->program_stack.memory)
        divide_further(p, &t->program_stack, sp);
    else
        divide_first(p, sp);
    uintptr_t top = p->program.high - SAVE_AREA, lowest = p->program.low + PROGRAM_STACK_MIN;
    if (top < lowest || start_size > top - lowest)
        kernel_crash("code_run: the stack of thread %s is too small", thread_own_name());
    p->program_sp = (top - start_size) / 16 * 16;
    if (PROTECT_PROGRAMS)
        prepare_registers(p, function);
    else
        fill_lowest(&p->program);
    fill_lowest(&p->kernel);
    *return_address(p) = function + CALL_LENGTH; /* until its first call, thread_position says function */
    return start_size > 0 ? (void *)p->program_sp : NULL;
}

/* ---- Crashes ---- */

static inline bool inside(uintptr_t p, size_t size, uintptr_t start, uintptr_t end)
{
    return p >= start && p <= end && size <= end - p;
}

/* The program or the library whose code has this instruction, or NULL. */
static const CodePart *IRAM_ATTR part_at(const Code *code, uintptr_t instruction)
{
    for (const CodePart *part = code->parts; part < code->parts + code->part_count; part++) {
        for (size_t i = 0; i < part->count; i++) {
            const ElfSegment *s = &part->segments[i];
            uintptr_t start = part->base + s->p_vaddr;

            if (s->p_type == PT_LOAD && (s->p_flags & PF_X) &&
                inside(instruction, 1, start, start + s->p_memsz))
                return part;
        }
    }
    return NULL;
}

static bool IRAM_ATTR code_contains(const Code *code, uintptr_t instruction)
{
    return part_at(code, instruction) != NULL;
}

static void IRAM_ATTR clear_guard(void)
{
    assist_debug_hal_sp_int_clear(0);
}

/* The program of the running thread, if its instructions are what was interrupted and its registers
 * are in its stack. A sp far outside is another matter: the processor has already written there. */
static ProgramState *IRAM_ATTR interrupted_program(const RvExcFrame *frame)
{
    if (xPortInIsrContext())
        return NULL;

    Thread *t = thread_self();
    uintptr_t at = (uintptr_t)frame;

    if (!t || !atomic_load(&t->program.in_program))
        return NULL;
    if (PROTECT_PROGRAMS ? frame->mepc != (long)return_to_user
                         : at < t->program.lowest || at >= t->program.program.high)
        return NULL;
    return &t->program;
}

/* The running program goes on in leave_program_crashed, with interrupts still masked. */
static void IRAM_ATTR take_out(ProgramState *p, RvExcFrame *frame)
{
    atomic_store(&p->in_program, false);
    frame->mepc = (uintptr_t)leave_program_crashed;
    RV_CLEAR_CSR(mstatus, MSTATUS_MPIE);
    /* Now, since the other core gets the guard's interrupt too, until it is cleared. */
    assist_debug_hal_sp_mon_disable(0);
    clear_guard();
}

/* The registers of a thread that isn't running: an interrupt has saved them. */
static RvExcFrame *IRAM_ATTR saved_registers(const Thread *t)
{
    return (RvExcFrame *)t->tcb.pxDummy1; /* pxTopOfStack */
}

/* A program that isn't running goes on in way_out when its turn comes. */
static void IRAM_ATTR take_out_saved(Thread *t, void (*way_out)(void))
{
    atomic_store(&t->program.in_program, false);
    saved_registers(t)->mepc = (uintptr_t)way_out;
    /* Until it leaves, the reserve is part of its stack, or the guard would stop it again. */
    if (!PROTECT_PROGRAMS)
        t->tcb.pxDummy6 = (void *)t->program.lowest;
}

static void IRAM_ATTR take_out_overflowed(Thread *t)
{
    t->program.crash_overflow = true;
    t->program.crash_instruction = saved_registers(t)->mepc;
    take_out_saved(t, leave_program_crashed);
}

/* The numbers of the processor. */
enum {
    NO_CODE = 0, /* not aligned */
    NO_CODE_ACCESS,
    INVALID_INSTRUCTION,
    BREAKPOINT,
    READ_NOT_ALIGNED,
    READ_FAULT,
    WRITE_NOT_ALIGNED,
    WRITE_FAULT,
};

/* With memory protection: sp is below the program's part of the stack, and the access that was
 * refused is between the two. Below a given stack is other memory of the program, which the overflow
 * went through unseen, so there any fault with such an sp is one. */
static bool IRAM_ATTR ran_out_of_stack(const Thread *t)
{
    const ProgramState *p = &t->program;
    uintptr_t sp = registers_of(p)->sp;

    if (t->program_stack.given)
        return sp < p->program.low;
    return (p->crash_cause == READ_FAULT || p->crash_cause == WRITE_FAULT) &&
           p->crash_address >= sp && p->crash_address < p->program.low;
}

bool IRAM_ATTR code_fault(void *frame)
{
    RvExcFrame *registers = frame;
    ProgramState *p = interrupted_program(registers);

    if (!p)
        return false;
    p->crash_cause = registers->mcause;
    p->crash_address = registers->mtval;
    p->crash_instruction = PROTECT_PROGRAMS ? registers_of(p)->pc : (uintptr_t)registers->mepc;
    p->crash_overflow = PROTECT_PROGRAMS && ran_out_of_stack(thread_self());
    take_out(p, registers);
    return true;
}

/* An interrupt saved its registers below the end of the program's stack. */
static bool IRAM_ATTR saved_too_low(const Thread *t)
{
    uintptr_t at = (uintptr_t)t->tcb.pxDummy1;

    return atomic_load(&t->program.in_program) && at >= t->program.lowest &&
           at < t->program.program.low;
}

bool IRAM_ATTR code_overflow(void *frame)
{
    if (PROTECT_PROGRAMS) /* the guard is off while a program runs, and its stack isn't used for it */
        return false;

    RvExcFrame *registers = frame;
    ProgramState *p = interrupted_program(registers);

    if (p && (uintptr_t)frame < p->program.low) {
        uintptr_t place = assist_debug_hal_get_sp_ovf_pc(0);

        p->crash_overflow = true;
        /* The guard's own is exact, unless it was an interrupt that passed the end. */
        p->crash_instruction = code_contains(p->code, place) ? place : registers->mepc;
        take_out(p, registers);
        return true;
    }

    /* The guard's interrupt waits while one of a higher level runs, which may also change to
     * another thread. */
    Thread *t = threads_find(saved_too_low);
    if (!t)
        return false;
    take_out_overflowed(t);
    clear_guard();
    return true;
}

bool code_stack_full(Thread *t)
{
    uintptr_t at = (uintptr_t)t->tcb.pxDummy1;

    if (PROTECT_PROGRAMS || !atomic_load(&t->program.in_program) || at < t->program.lowest ||
        at >= t->program.program.high)
        return false;
    take_out_overflowed(t);
    return true;
}

/* The PC tool finds the function and the line (scripts/pc_link/functions.py). */
static void describe_place(const Code *code, uintptr_t instruction, CodeEnd *end)
{
    const CodePart *part = part_at(code, instruction);

    if (!part) {
        snprintf(end->where, sizeof end->where, "code outside the program");
        return;
    }
    CodePosition place = load_position(part, instruction);
    snprintf(end->where, sizeof end->where, "position 0x%lx%s%s", (unsigned long)place.position,
             place.library[0] ? " of " : "", place.library);
}

static void describe_crash(const ProgramState *p, CodeEnd *end)
{
    unsigned long address = p->crash_address;

    end->reason = CODE_CRASHED;
    if (p->crash_overflow) {
        snprintf(end->what, sizeof end->what, "stack overflow");
    } else {
        switch (p->crash_cause) {
        case NO_CODE:
        case NO_CODE_ACCESS:
            snprintf(end->what, sizeof end->what, "read from 0x%lx",
                     (unsigned long)p->crash_instruction);
            break;
        case INVALID_INSTRUCTION:
        case BREAKPOINT:
            snprintf(end->what, sizeof end->what, "invalid instruction");
            break;
        case READ_NOT_ALIGNED:
        case READ_FAULT:
            snprintf(end->what, sizeof end->what, "read from 0x%lx", address);
            break;
        case WRITE_NOT_ALIGNED:
        case WRITE_FAULT:
            snprintf(end->what, sizeof end->what, "write to 0x%lx", address);
            break;
        default:
            snprintf(end->what, sizeof end->what, "fault %u of the processor",
                     (unsigned)p->crash_cause);
        }
    }
    describe_place(p->code, p->crash_instruction, end);
}

/* ---- Running ---- */

static void forget_interrupt(ProgramState *p);

/* gate.S came to code_run by longjmp, with interrupts masked and the guard off. */
static void end_leaving(const ProgramState *p)
{
    fill_lowest(&p->own); /* a crash may have saved registers there */
    clear_guard();
    esp_hw_stack_guard_monitor_start();
    RV_SET_CSR(mstatus, MSTATUS_MIE);
}

static uintptr_t function_of(const Code *code, const CodeRun *run)
{
    return run->run ? (uintptr_t)run->run : (uintptr_t)code->entry;
}

/* With memory protection a program that returns doesn't come back here, but by way_out. */
static int call_function(const Code *code, const CodeRun *run, void *start)
{
    if (!run->run)
        return program_call(function_of(code, run), (uintptr_t)program_gate, (uintptr_t)start);
    program_call(function_of(code, run), (uintptr_t)run->data, 0);
    return 0;
}

static void run_program(Thread *t, Code *code, const CodeRun *run, CodeEnd *end)
{
    ProgramState *p = &t->program;
    uintptr_t sp;

    p->handler = run->handler;
    p->context = run->context;
    __asm__ volatile("mv %0, sp" : "=r"(sp));
    void *start = prepare_stacks(t, code, function_of(code, run), sp,
                                 run->run ? 0 : run->start_size);
    if (start)
        run->write_start(run->context, start);
    switch (setjmp(p->way_out)) {
    case 0:
        end->result = call_function(code, run, start);
        end->reason = CODE_FINISHED;
        break;
    case WAY_FINISHED:
        end_leaving(p);
        end->result = run->run ? 0 : (int)p->result;
        end->reason = CODE_FINISHED;
        break;
    case WAY_STOPPED:
        end_leaving(p);
        end->reason = CODE_STOPPED;
        break;
    default:
        end_leaving(p);
        describe_crash(p, end);
    }
    forget_interrupt(p);
    p->code = NULL;
    p->kernel = (StackLimits){ 0 };

    /* The stop came as the program was returning. A crash is still told. */
    if (atomic_exchange(&p->stopping, false) && end->reason != CODE_CRASHED)
        *end = (CodeEnd){ .reason = CODE_STOPPED };
}

static void check_may_run(const Thread *t, Code *code)
{
    if (!t)
        kernel_crash("code_run called outside the kernel's threads");
    if (t->program.code)
        kernel_crash("code_run called by the program's own call to the kernel");
    if (t->program_stack.memory && !t->program_stack.limits.low)
        kernel_crash("code_run: thread %s has already run its program", thread_own_name());
    if (!t->program_stack.memory && atomic_exchange(&code->first_running, true))
        kernel_crash("code_run: another first thread is in this copy of the program");
}

/* From here on the program's other threads can't use this one's stack. */
static void close_stack(Thread *t, Code *code)
{
    if (t->program_stack.memory) {
        if (!t->program_stack.given)
            code_remove_memory(code, (void *)t->program_stack.limits.low);
        t->program_stack.limits.low = 0; /* one store: another thread may be measuring it (thread.c) */
    } else {
        close_first_stack(&code->given_areas);
        atomic_store(&code->first_running, false);
    }
}

void code_run(Code *code, const CodeRun *run, CodeEnd *end)
{
    Thread *t = thread_self();
    uintptr_t function = (uintptr_t)run->run;

    check_may_run(t, code);
    atomic_fetch_add(&code->running, 1);
    *end = (CodeEnd){ 0 };
    if (atomic_exchange(&t->program.stopping, false)) {
        end->reason = CODE_STOPPED;
    } else if (function && (function % 2 != 0 || !code_contains(code, function))) {
        end->reason = CODE_CRASHED;
        snprintf(end->what, sizeof end->what, "bad function 0x%lx", (unsigned long)function);
        describe_place(code, function, end);
    } else {
        run_program(t, code, run, end);
    }
    close_stack(t, code);
    atomic_fetch_sub(&code->running, 1);
}

/* What may be used of the program's stack. */
static size_t usable(const StackLimits *stack)
{
    return stack->high - SAVE_AREA - stack->low;
}

/* It takes no area: the program can use the memory already, and goes on having it. */
static Thread *create_on_given(const char *name, void (*run)(void *), void *arg, void *memory, size_t stack,
                               int priority)
{
    uintptr_t start = (uintptr_t)memory;
    ProgramStack its = { .memory = memory, .given = true,
                         .limits = { start + (PROTECT_PROGRAMS ? 0 : RESERVE), start + stack } };

    memset(memory, STACK_FILL, stack);
    return thread_create_with(name, run, arg, THREAD_KERNEL_STACK_SIZE, priority, its);
}

Thread *code_thread_create(Code *code, const char *name, void (*run)(void *), void *arg, void *memory,
                           size_t stack, int priority)
{
    if (memory)
        return create_on_given(name, run, arg, memory, stack, priority);

    /* Without memory protection registers may be saved below the program's part, and the limits are
     * rounded. */
    size_t below = PROTECT_PROGRAMS ? 0 : RESERVE;
    size_t size = PROTECT_PROGRAMS ? stack : RESERVE + stack + 2 * AREA_ALIGNMENT;
    ProgramStack its = { .memory = mem_alloc_area(&size) };

    if (!its.memory)
        return NULL;
    memset(its.memory, STACK_FILL, size);
    uintptr_t start = (uintptr_t)its.memory;
    its.limits.low = (start + below + AREA_ALIGNMENT - 1) / AREA_ALIGNMENT * AREA_ALIGNMENT;
    its.limits.high = (start + size) / AREA_ALIGNMENT * AREA_ALIGNMENT;
    void *low = (void *)its.limits.low;
    if (code_add_memory(code, low, usable(&its.limits), true) != OK) {
        mem_free(its.memory);
        return NULL;
    }
    Thread *t = thread_create_with(name, run, arg, THREAD_KERNEL_STACK_SIZE, priority, its);
    if (!t)
        code_remove_memory(code, low);
    return t;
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

/* The variables that only the loader fills in. */
static bool touches_read_only(const Code *code, uintptr_t p, size_t size)
{
    for (const CodePart *part = code->parts; part < code->parts + code->part_count; part++) {
        for (size_t i = 0; i < part->count; i++) {
            const ElfSegment *s = &part->segments[i];
            uintptr_t start = part->base + s->p_vaddr;

            if (s->p_type == PT_GNU_RELRO && p < start + s->p_memsz && p + size > start)
                return true;
        }
    }
    return false;
}

/* The register of rules of each entry for given memory, and the place of its byte there. */
static const struct {
    uint8_t rules, shift;
} given_entries[GIVEN_AREAS] = {
    { 0, 24 }, { 1, 0 }, { 1, 8 }, { 1, 16 }, { 2, 0 }, { 2, 8 }, { 2, 16 }, { 2, 24 },
};

static void set_rule(GivenAreas *areas, int index, uint32_t rule)
{
    uint32_t *rules = &areas->rules[given_entries[index].rules];
    unsigned shift = given_entries[index].shift;

    *rules = (*rules & ~(0xffu << shift)) | rule << shift;
}

/* Another thread of the program may go on in the middle of either change, so the rule comes after the
 * address. This one gets them when its call ends. */
Error code_add_memory(Code *code, void *start, size_t size, bool write)
{
    size_t area = area_size(size);
    GivenPiece *piece;

    if (PROTECT_PROGRAMS && (uintptr_t)start % area != 0)
        return ERROR_NO_MEMORY;
    lock(&code->giving);
    Error e = given_add(&code->given, start, size, write, PROTECT_PROGRAMS ? GIVEN_AREAS : INT_MAX,
                        &piece);
    if (e == OK && PROTECT_PROGRAMS) {
        GivenAreas *areas = &code->given_areas;

        area = area_size(atomic_load(&piece->end) - (uintptr_t)start); /* it may have been given larger before */
        areas->addresses[piece->index] = ((uintptr_t)start | (area - 1) >> 1) >> PMP_SHIFT;
        atomic_signal_fence(memory_order_release);
        set_rule(areas, piece->index,
                 PMP_NAPOT | PMP_R | (atomic_load(&piece->write) ? PMP_W : 0));
    }
    unlock(&code->giving);
    return e;
}

void code_remove_memory(Code *code, void *start)
{
    lock(&code->giving);
    int index = given_remove(&code->given, start);
    if (index >= 0 && PROTECT_PROGRAMS)
        set_rule(&code->given_areas, index, 0);
    unlock(&code->giving);
}

bool code_owns_memory(const void *pointer, size_t size, bool write)
{
    const Thread *t = thread_self();
    uintptr_t p = (uintptr_t)pointer;

    if (!t || !t->program.code)
        kernel_crash("code_owns_memory called outside code_run");
    if (size == 0)
        return true;
    /* A given stack is looked for as any other memory: it may be in a block that was closed meanwhile. */
    if (!t->program_stack.given &&
        inside(p, size, t->program.program.low, t->program.program.high - SAVE_AREA))
        return true;

    Code *code = t->program.code;
    const StackLimits first = { code->given_areas.first_stack[0] << PMP_SHIFT,
                                code->given_areas.first_stack[1] << PMP_SHIFT };
    if (given_owns(&code->given, p, size, write) ||
        (!write && inside(p, size, code->entries, code->entries + code->entries_size)) ||
        (first.high > 0 && inside(p, size, first.low, first.high - SAVE_AREA)))
        return true;
    for (const CodePart *part = code->parts; part < code->parts + code->part_count; part++) {
        for (size_t i = 0; i < part->count; i++) {
            const ElfSegment *s = &part->segments[i];
            uintptr_t start = part->base + s->p_vaddr;

            if (s->p_type == PT_LOAD && (s->p_flags & (write ? PF_W : PF_R)) &&
                inside(p, size, start, start + s->p_memsz))
                return !write || !touches_read_only(code, p, size);
        }
    }
    return false;
}

void *code_context(void)
{
    const Thread *t = thread_self();

    return t && t->program.code ? t->program.context : NULL;
}

bool code_stack_has(const void *p)
{
    const Thread *t = thread_self();
    const StackLimits *stack = &t->program.program;

    return !t->program_stack.given && (uintptr_t)p >= stack->low && (uintptr_t)p < stack->high;
}

/* ---- Stopping and pausing ----
 *
 * Asked for by other threads. They share the program's core, so while one of them runs, the program
 * doesn't, and with interrupts masked that stays so. */

/* Of a thread that isn't running, in the program's own instructions. */
static uintptr_t next_instruction(const Thread *t)
{
    const RvExcFrame *saved = saved_registers(t);
    uintptr_t next = PROTECT_PROGRAMS ? registers_of(&t->program)->pc : (uintptr_t)saved->mepc;

    /* On its way into the gate, or just back from there, it is still in the call. */
    return code_contains(t->program.code, next) ? next : (uintptr_t)saved->ra - CALL_LENGTH;
}

static void interrupt_if_asked(Thread *t);

static portMUX_TYPE asking_lock = portMUX_INITIALIZER_UNLOCKED;

static void begin_asking(const char *call)
{
    if (xPortGetCoreID() != 0)
        kernel_crash("%s called on core 1", call);
    portENTER_CRITICAL(&asking_lock);
}

/* Any change of thread that the calls to FreeRTOS asked for happens here. */
static void end_asking(void)
{
    portEXIT_CRITICAL(&asking_lock);
}

static void end_suspension(Thread *t)
{
    if (t->program.suspended) {
        t->program.suspended = false;
        vTaskResume(t->task);
    }
}

/* In a call to the kernel, the gate then doesn't go back to the program. */
void code_stop(Thread *t)
{
    begin_asking("code_stop");
    atomic_store(&t->program.stopping, true);
    if (atomic_load(&t->program.in_program))
        take_out_saved(t, leave_program_stopped);
    else
        thread_wake(t);
    end_suspension(t);
    end_asking();
}

/* In a call to the kernel, the gate suspends the thread, in wait_paused. */
void code_pause(Thread *t)
{
    ProgramState *p = &t->program;

    begin_asking("code_pause");
    atomic_store(&p->pausing, true);
    if (atomic_load(&p->in_program) && !p->suspended) {
        p->suspended = true;
        vTaskSuspend(t->task);
    }
    end_asking();
}

void code_resume(Thread *t)
{
    begin_asking("code_resume");
    atomic_store(&t->program.pausing, false);
    interrupt_if_asked(t);
    end_suspension(t);
    end_asking();
}

/* For gate.S, which then checks again: another pause may have come since. A wake of the thread
 * doesn't end the wait, and stays for its next thread_sleep. */
void wait_paused(void)
{
    ProgramState *p = &thread_self()->program;

    begin_asking("wait_paused");
    if (atomic_load(&p->pausing) && !atomic_load(&p->stopping)) {
        p->suspended = true;
        vTaskSuspend(NULL);
    }
    end_asking();
}

/* ---- Interrupting ----
 *
 * The program's function runs in the program's stack, below an InterruptFrame, and by program_interrupt
 * (traps.S), which then asks for end_interrupt. Without memory protection there is none of it. */

/* Another thread may be asking at the same time. */
static void forget_interrupt(ProgramState *p)
{
    begin_asking("code_run");
    p->interrupt = NULL;
    p->given_inside = false;
    atomic_store(&p->asked, false);
    atomic_store(&p->interrupted, false);
    end_asking();
}

#if PROTECT_PROGRAMS

/* The program goes on in program_interrupt, which needs the function in a0. Returns the frame, of which only
 * where the program was is filled in, or NULL if there is no room: then nothing has changed. */
static InterruptFrame *begin_interrupt(ProgramState *p)
{
    Registers *registers = registers_of(p);
    uintptr_t sp = registers->sp;

    if (sp < p->program.low || sp > p->program.high - SAVE_AREA ||
        sp - p->program.low < sizeof(InterruptFrame) + 15)
        return NULL;
    InterruptFrame *frame = (InterruptFrame *)((sp - sizeof *frame) / 16 * 16);
    *frame = (InterruptFrame){ .pc = registers->pc, .sp = sp };
    registers->pc = (uintptr_t)program_interrupt;
    registers->sp = (uintptr_t)frame;
    atomic_store(&p->asked, false);
    atomic_store(&p->interrupted, true);
    return frame;
}

/* Of a thread that isn't running. FreeRTOS gives it the ones in the save area when it goes on, and the function
 * must find no loop: it could be the code that the program was in. */
static void take_loops(Thread *t, RvHWLPSaveArea *loops)
{
    const RvCoprocSaveArea *area = pxPortGetCoprocArea(&t->tcb, false, HWLP_COPROC_IDX);

    if (!(area->sa_enable & 1 << HWLP_COPROC_IDX)) /* it never had any */
        return;
    RvHWLPSaveArea *saved = (RvHWLPSaveArea *)area->sa_coprocs[HWLP_COPROC_IDX];
    *loops = *saved;
    saved->count0 = saved->count1 = 0;
}

/* The program isn't running, and its next instruction is its own. */
static void interrupt_instructions(Thread *t)
{
    ProgramState *p = &t->program;
    RvExcFrame *saved = saved_registers(t);
    InterruptFrame *frame = begin_interrupt(p);

    if (!frame) {
        p->crash_overflow = true;
        p->crash_instruction = next_instruction(t);
        take_out_saved(t, leave_program_crashed);
        return;
    }
    frame->ra = saved->ra;
    const uintptr_t temporary[] = { saved->t0, saved->t1, saved->t2, saved->t3,
                                    saved->t4, saved->t5, saved->t6 };
    const uintptr_t arguments[] = { saved->a0, saved->a1, saved->a2, saved->a3,
                                    saved->a4, saved->a5, saved->a6, saved->a7 };
    memcpy(frame->t, temporary, sizeof frame->t);
    memcpy(frame->a, arguments, sizeof frame->a);
    take_loops(t, &frame->loops);
    saved->a0 = (uintptr_t)p->interrupt;
}

/* If the program is in a call, gate.S does it. */
static void interrupt_if_asked(Thread *t)
{
    const ProgramState *p = &t->program;

    if (atomic_load(&p->in_program) && atomic_load(&p->asked) && !atomic_load(&p->interrupted))
        interrupt_instructions(t);
}

/* From gate.S, with interrupts masked, when the program's call is over. The other registers of the frame
 * stay 0: a program expects to lose them in a call. False: there was no room, and it crashed. */
bool interrupt_after_call(Thread *t)
{
    ProgramState *p = &t->program;
    Registers *registers = registers_of(p);
    InterruptFrame *frame = begin_interrupt(p);

    if (!frame) {
        p->crash_overflow = true;
        p->crash_instruction = registers->ra - CALL_LENGTH;
        return false;
    }
    frame->ra = registers->ra;
    frame->a[0] = (uintptr_t)registers->result;
    registers->result = (long)p->interrupt;
    return true;
}

/* The program could have written any address there, and at the end of a loop the processor jumps in the kernel
 * too. A loop of the kernel, left behind by a call, isn't the program's either. */
static uint32_t own_count(const Code *code, long start, long end, long count)
{
    return code_contains(code, (uintptr_t)start) && code_contains(code, (uintptr_t)end) ? (uint32_t)count : 0;
}

/* Into the processor, of the running thread. From here on until the program, nothing may use a loop. */
static void put_loops(const Code *code, const RvHWLPSaveArea *loops)
{
    uint32_t count0 = own_count(code, loops->start0, loops->end0, loops->count0);
    uint32_t count1 = own_count(code, loops->start1, loops->end1, loops->count1);

    RV_WRITE_CSR(CSR_LOOP0_COUNT, 0);
    RV_WRITE_CSR(CSR_LOOP1_COUNT, 0);
    RV_WRITE_CSR(CSR_LOOP0_START_ADDR, loops->start0);
    RV_WRITE_CSR(CSR_LOOP0_END_ADDR, loops->end0);
    RV_WRITE_CSR(CSR_LOOP1_START_ADDR, loops->start1);
    RV_WRITE_CSR(CSR_LOOP1_END_ADDR, loops->end1);
    RV_WRITE_CSR(CSR_LOOP0_COUNT, count0);
    RV_WRITE_CSR(CSR_LOOP1_COUNT, count1);
    /* Or FreeRTOS would bring back what it saved before. */
    RV_WRITE_CSR(CSR_HWLP_STATE_REG, HWLP_DIRTY_STATE);
}

/* From gate.S, with interrupts masked, when the program says that its function has returned. Its sp may be
 * anything. The frame is only what the program will have in its registers, so its values need no check. */
int end_interrupt(Thread *t)
{
    ProgramState *p = &t->program;
    Registers *registers = registers_of(p);
    const InterruptFrame *frame = (const InterruptFrame *)registers->sp;

    if (!(atomic_load(&p->interrupted) || p->given_inside) || registers->sp % 16 != 0 ||
        !inside(registers->sp, sizeof *frame, p->program.low, p->program.high - SAVE_AREA)) {
        p->crash_overflow = false;
        p->crash_cause = INVALID_INSTRUCTION;
        p->crash_instruction = registers->pc - 4; /* the ecall */
        return INTERRUPT_WRONG;
    }
    if (atomic_load(&p->asked)) {
        atomic_store(&p->asked, false);
        atomic_store(&p->interrupted, true);
        registers->pc = (uintptr_t)program_interrupt;
        registers->result = (long)p->interrupt;
        return INTERRUPT_AGAIN;
    }
    atomic_store(&p->interrupted, false);
    registers->pc = frame->pc;
    registers->sp = frame->sp;
    registers->t0 = frame->t[0];
    registers->t1 = frame->t[1];
    put_loops(p->code, &frame->loops);
    return INTERRUPT_RESTORE;
}

#else

static void interrupt_if_asked(Thread *t)
{
    (void)t;
}

#endif

Error code_set_interrupt(void (*function)(void))
{
    Thread *t = thread_self();

    if (!t || !t->program.code)
        kernel_crash("code_set_interrupt called outside code_run");
    if (!PROTECT_PROGRAMS)
        return ERROR_NOT_SUPPORTED;

    ProgramState *p = &t->program;
    begin_asking("code_set_interrupt");
    p->interrupt = function;
    if (!function)
        atomic_store(&p->asked, false);
    if (atomic_exchange(&p->interrupted, false))
        p->given_inside = true;
    end_asking();
    return OK;
}

/* While it is paused, code_resume begins it, so that more requests until then are still one. */
bool code_interrupt(Thread *t)
{
    ProgramState *p = &t->program;

    begin_asking("code_interrupt");
    bool will_run = p->interrupt && !atomic_load(&p->interrupted);
    if (p->interrupt)
        atomic_store(&p->asked, true);
    if (will_run && !atomic_load(&p->in_program))
        thread_wake(t);
    if (!p->suspended)
        interrupt_if_asked(t);
    end_asking();
    return will_run;
}

bool code_interrupt_waits(void)
{
    const Thread *t = thread_self();

    return t && atomic_load(&t->program.asked) && !atomic_load(&t->program.interrupted);
}

/* ---- Where it is ---- */

static bool find_position(const Thread *t, CodePosition *position)
{
    const ProgramState *p = &t->program;

    if (!p->code || !p->kernel.high) /* it may be between the two, on its way into the program */
        return false;
    uintptr_t place = atomic_load(&p->in_program) ? next_instruction(t)
                                                  : *return_address(p) - CALL_LENGTH;
    const CodePart *part = part_at(p->code, place);
    if (!part)
        return false;
    *position = load_position(part, place);
    return true;
}

bool thread_position(const Thread *t, CodePosition *position)
{
    if (threads_frozen()) {
        /* Nobody saved the registers of the thread that core 0 was running. */
        bool running = xTaskGetCurrentTaskHandleForCore(0) == t->task;

        return !(running && atomic_load(&t->program.in_program)) && find_position(t, position);
    }
    begin_asking("thread_position");
    bool found = find_position(t, position);
    end_asking();
    return found;
}
