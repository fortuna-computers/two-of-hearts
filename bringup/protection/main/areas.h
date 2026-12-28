// The processor's list of areas (PMP): what programs, in user mode, may touch.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PMP_ENTRIES 32

typedef struct {
    uint8_t rule;
    uint32_t address;
} entry_t;

// Limits of the areas of a program, as the processor wants them (addresses / 4). The variables
// begin where the code ends.
typedef struct {
    uint32_t code, variables, variables_end, stack, stack_end;
} areas_t;

// What was in the list of each core before ours, as the bootloader left it.
extern entry_t areas_before[2][PMP_ENTRIES];

void areas_read(entry_t entries[PMP_ENTRIES]); // of this core

areas_t areas_make(const void *code, const void *variables, const void *variables_end,
                   const void *stack, const void *stack_end);

// From now on programs on this core have these. Any may be NULL: then they have none.
void areas_load(const areas_t *areas);

// Locks the kernel's code against writing, also by the kernel, until a reset. On this core.
void areas_lock_kernel_code(void);
