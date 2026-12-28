#include "traps.h"

#include <stddef.h>

#include "esp_attr.h"
#include "esp_cpu.h"
#include "hal/assist_debug_hal.h"
#include "offsets.h"
#include "riscv/rvruntime-frames.h"
#include "soc/soc.h"

program_t programs[PROGRAMS];
volatile uint32_t calls, switches;
bool load_areas = true;

typedef struct {
    uint32_t program, sp, pc, gp, tp, t0, ra, kernel_tp;
} frame_t; // what traps.S keeps at kernel_sp

_Static_assert(offsetof(frame_t, sp) == FRAME_SP && offsetof(frame_t, pc) == FRAME_PC &&
                   offsetof(frame_t, gp) == FRAME_GP && offsetof(frame_t, tp) == FRAME_TP &&
                   offsetof(frame_t, t0) == FRAME_T0 && offsetof(frame_t, ra) == FRAME_RA &&
                   offsetof(frame_t, kernel_tp) == FRAME_KERNEL_TP &&
                   sizeof(frame_t) == FRAME_SIZE,
               "offsets.h is out of date");
_Static_assert(offsetof(program_t, kernel_sp) == PROGRAM_KERNEL_SP &&
                   offsetof(program_t, cause) == PROGRAM_CAUSE &&
                   offsetof(program_t, value) == PROGRAM_VALUE &&
                   offsetof(program_t, our_vectors) == PROGRAM_OUR_VECTORS,
               "offsets.h is out of date");

void enter_user_mode(program_t *program, uint32_t pc, uint32_t sp, const uint32_t args[4]);
void return_to_user(void);
void leave_user_mode(void);

void call_nothing(void); // called by traps.S
IRAM_ATTR void call_nothing(void)
{
    calls++;
}

static IRAM_ATTR program_t *program_of(TaskHandle_t task)
{
    for (int i = 0; i < PROGRAMS; i++)
        if (programs[i].task == task)
            return &programs[i];
    return NULL;
}

void run_in_user_mode(program_t *program, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    const uint32_t args[4] = {a0, a1, a2, a3};

    program->overflow = false;
    program->pc = 0;
    areas_load(&program->areas); // from here on, each change of thread does it
    program->in_user = true;
    enter_user_mode(program, (uint32_t)program->code, program->stack_end, args);
    program->in_user = false;
    // A sp that passed the end leaves the guard's interrupt waiting.
    assist_debug_hal_sp_int_clear(0);
    assist_debug_hal_sp_mon_enable(0);
}

// ---- Faults ----

void __real_xt_unhandled_exception(RvExcFrame *frame);
void __real_panicHandler(RvExcFrame *frame);
void __wrap_xt_unhandled_exception(RvExcFrame *frame);
void __wrap_panicHandler(RvExcFrame *frame);

static volatile bool expecting_fault, fault_came;

bool kernel_is_refused(void (*access)(uint32_t address), uint32_t address)
{
    fault_came = false;
    expecting_fault = true;
    access(address);
    expecting_fault = false;
    return fault_came;
}

// The program whose instructions were interrupted, or NULL if the kernel's were.
static IRAM_ATTR program_t *interrupted_program(const RvExcFrame *frame)
{
    if (esp_cpu_get_core_id() != 0 || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING ||
        xPortInIsrContext())
        return NULL;
    program_t *program = program_of(xTaskGetCurrentTaskHandle());
    if (program == NULL || !program->in_user)
        return NULL;
    const bool from_user = program->our_vectors ? frame->mepc == (long)return_to_user
                                                : (frame->mstatus & MSTATUS_MPP_BITS) == 0;
    return from_user ? program : NULL;
}

static IRAM_ATTR void end_program(program_t *program, RvExcFrame *frame)
{
    const frame_t *saved = (const frame_t *)program->kernel_sp;

    program->pc = program->our_vectors ? saved->pc : (uint32_t)frame->mepc;
    frame->mepc = (long)leave_user_mode;
    frame->t0 = (long)program->kernel_sp;
    RV_SET_CSR(mstatus, MSTATUS_MPP_BITS);
    RV_CLEAR_CSR(mstatus, MSTATUS_MPIE_BIT);
}

IRAM_ATTR void __wrap_xt_unhandled_exception(RvExcFrame *frame)
{
    program_t *program = interrupted_program(frame);

    if (program == NULL) {
        if (!expecting_fault)
            __real_xt_unhandled_exception(frame);
        fault_came = true;
        frame->mepc += 4; // the accesses tried have instructions of 4 bytes
        return;
    }
    if (frame->mcause == CAUSE_ECALL && frame->a7 != CALL_EXIT) { // only with IDF's vectors
        call_nothing();
        frame->mepc += 4;
        return;
    }
    program->cause = frame->mcause;
    program->value = frame->mcause == CAUSE_ECALL ? frame->a0 : frame->mtval;
    end_program(program, frame);
}

// Only the guard of the stack may be the program's doing.
IRAM_ATTR void __wrap_panicHandler(RvExcFrame *frame)
{
    const bool guard = frame->mcause == ETS_ASSIST_DEBUG_INUM;

    // Both cores get the interrupt of either's guard.
    if (guard && !assist_debug_hal_is_sp_ovf_fired(esp_cpu_get_core_id()))
        return;
    program_t *program = guard ? interrupted_program(frame) : NULL;
    if (program == NULL) {
        __real_panicHandler(frame);
        return;
    }
    assist_debug_hal_sp_mon_disable(0);
    assist_debug_hal_sp_int_clear(0);
    program->overflow = true;
    program->cause = frame->mcause;
    program->value = 0;
    end_program(program, frame);
}

// ---- Vectors ----

void our_exception_vector(void);
extern const int our_table, _vector_table, _mtvt_table;

void vectors_install(bool ours)
{
    for (int i = 0; i < PROGRAMS; i++)
        programs[i].our_vectors = ours;
    portDISABLE_INTERRUPTS();
    RV_WRITE_CSR(mscratch, 0);
    esp_cpu_intr_set_ivt_addr(ours ? (const void *)our_exception_vector
                                   : (const void *)&_vector_table);
    esp_cpu_intr_set_mtvt_addr(ours ? &our_table : &_mtvt_table);
    portENABLE_INTERRUPTS();
}

// ---- The change of thread ----

void before_switch(uint32_t mstatus); // called by traps.S
uint32_t after_switch(uint32_t mstatus);

IRAM_ATTR void before_switch(uint32_t mstatus)
{
    if (esp_cpu_get_core_id() != 0)
        return;
    program_t *program = program_of(xTaskGetCurrentTaskHandle());
    if (program != NULL)
        program->mode = mstatus & MSTATUS_MPP_BITS;
}

IRAM_ATTR uint32_t after_switch(uint32_t mstatus)
{
    if (esp_cpu_get_core_id() != 0)
        return mstatus;
    program_t *program = program_of(xTaskGetCurrentTaskHandle());
    if (program == NULL)
        return mstatus | MSTATUS_MPP_BITS;
    switches++;
    if (load_areas)
        areas_load(&program->areas);
    return (mstatus & ~MSTATUS_MPP_BITS) | program->mode;
}
