// Entering user mode, and what brings the processor back from it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "areas.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// A program and the thread that runs it. The thread's stack has the program's part, and above it
// the kernel's.
typedef struct {
    uint32_t kernel_sp; // the first four are read by the assembly
    uint32_t cause;     // why it ended: CAUSE_ECALL, or the processor's number of a fault
    uint32_t value;     // what it returned, or the address of the fault
    uint32_t our_vectors; // whether the saved registers go to the kernel's part of the stack
    uint32_t pc;        // where the fault was
    bool overflow;      // it was the guard of the stack
    bool in_user;
    uint32_t mode;      // of the processor, while another thread runs
    areas_t areas;
    TaskHandle_t task;
    uint8_t *code;
    uint32_t *variables;
    uint32_t stack_end; // of its part
} program_t;

#define PROGRAMS 2
extern program_t programs[PROGRAMS];

// Runs the program of the calling thread until it ends, with a0 to a3 as given.
void run_in_user_mode(program_t *program, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);

// Every trap of this core comes to our tables, or to IDF's. Only with no program running.
void vectors_install(bool ours);

// The calls that did nothing, counted.
extern volatile uint32_t calls;

// Whether a change of thread changes the areas too. On, except to measure what it costs.
extern bool load_areas;

// Changes of thread that ended in a program's.
extern volatile uint32_t switches;

// Runs `access` and tells whether the processor refused it to the kernel.
bool kernel_is_refused(void (*access)(uint32_t address), uint32_t address);
