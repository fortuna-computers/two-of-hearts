/* Shared by the files of platform/nano (and test/nano) only. */
#ifndef NANO_H
#define NANO_H

#include <setjmp.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "devices/graphics.h"
#include "devices/i2c.h"
#include "devices/network.h"
#include "devices/nvram.h"
#include "devices/rtc.h"
#include "devices/sound.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "given-memory.h"
#include "load.h"
#include "platform.h"

/* Below each stack, never used in normal running: after a stack overflow the crash code goes on
 * using the same stack, about 1.1 KB more, which would damage the heap that kshell then reads. */
#define SPARE 2048

/* What FreeRTOS fills new stacks with. It checks that the lowest 16 bytes still have it. */
#define STACK_FILL 0xa5

typedef struct {
    uintptr_t low, high;
} StackLimits;

/* The program that a thread is running. gate.S knows the places of the fields, by gate.h. */
typedef struct {
    StackLimits own;     /* the thread's whole stack, as FreeRTOS had it */
    StackLimits program; /* the program's: a part of own, or in a further thread its ProgramStack */
    StackLimits kernel;  /* only for the program's calls to the kernel: the Code's, or a part of own.
                          * high is 0 outside code_run */
    uintptr_t own_sp, own_tp; /* of program_call */
    uintptr_t program_sp;     /* where it starts; then, during a call to the kernel */
    GateHandler *handler;
    void *context;
    atomic_bool in_program; /* its instructions are running, not the kernel's */
    atomic_bool stopping;
    atomic_bool pausing;
    bool suspended; /* by a pause. A thread that waits for ever looks the same to FreeRTOS */
    /* How it crashed, written before it leaves: its stack ran out, or the processor's numbers. */
    bool crash_overflow;
    /* The function that interrupts it, only with memory protection. */
    atomic_bool asked;       /* it should run */
    atomic_bool interrupted; /* it runs now */
    bool given_inside;       /* code_set_interrupt was called while it ran, and it may still return */
    uintptr_t crash_instruction;
    uint32_t crash_cause;
    uintptr_t crash_address;
    long result;     /* of a program that finished, with memory protection */
    jmp_buf way_out; /* back to code_run */
    Code *code;      /* NULL: none */
    uintptr_t lowest; /* where the memory of the program's stack starts: its registers may be saved from
                       * here on, below program.low. Only without memory protection */
    void (*interrupt)(void); /* the program's function, or NULL */
} ProgramState;

/* The stack of a further thread of a program, apart from the thread's own, since the program's other
 * threads may write to it. */
typedef struct {
    uint8_t *memory;    /* NULL: not a further thread */
    bool given;         /* the memory is the program's own. Otherwise it is from mem_alloc_area, for this thread */
    StackLimits limits; /* the program's part of it. low is 0 once code_run is over */
} ProgramStack;

struct Thread {
    StaticTask_t tcb; /* first: gate.S takes FreeRTOS's current task for the Thread */
    ProgramState program;
    ProgramStack program_stack; /* its memory stays until the thread ends, if it isn't given */
    TaskHandle_t task;
    void (*run)(void *);
    void *arg;
    uint8_t *memory; /* the spare, then the stack */
    void *stack;
    size_t stack_size; /* without the spare, so that an overflow is still seen */
    atomic_int priority;
    _Atomic(Thread *) next; /* in one of the two lists */
};

#define KERNEL_STACK_SIZE (16 * 1024)

/* Of the limits of what a program may touch: the processor can't tell less apart. */
#define AREA_ALIGNMENT 128u

/* The smallest area with room for this: a power of two, and it must begin at a multiple of itself. For
 * at most the size of the PSRAM. */
static inline size_t area_size(size_t size)
{
    size_t area = AREA_ALIGNMENT;

    while (area < size)
        area *= 2;
    return area;
}

/* The entries for the memory that a program was given: 15, 24 to 26 and 28 to 31 (protection.c). */
#define GIVEN_AREAS 8

/* What they get, each time the program goes on: traps.S reads it, with interrupts masked. The rules of
 * four entries are together in one register, a byte for each. */
typedef struct {
    uint32_t addresses[GIVEN_AREAS]; /* in the order of the entries */
    uint32_t rules[3]; /* for 12 to 15, of which only the last is ours, 24 to 27 and 28 to 31. 0: nothing */
    uint32_t first_stack[2]; /* start and end of the first thread's stack. 0, 0: it isn't in the program */
} GivenAreas;

struct Code {
    CodeEntry *entry;
    uint8_t *block;    /* from mem_alloc, with the segments inside */
    uint8_t *kernel_stack; /* of the first thread: the spare, then KERNEL_STACK_SIZE bytes */
    /* Its memory: the code and what is only read, then the variables, and in the same area its libraries,
     * whole. Multiples of AREA_ALIGNMENT. */
    uintptr_t start, variables, end;
    uintptr_t entries; /* the list of the libraries' first functions, which the program only reads */
    size_t entries_size;
    atomic_int running;        /* threads in code_run */
    atomic_bool first_running; /* the first one is, which uses kernel_stack */
    Lock giving;               /* for the changes of given, and of its part of given_areas */
    GivenList given;           /* also the stacks of the further threads */
    GivenAreas given_areas;    /* all but first_stack only with memory protection */
    size_t part_count;
    CodePart parts[]; /* the program, then its libraries */
};

/* The most that the calls of the program's first thread have used of their stack, in bytes. */
size_t code_kernel_stack_used(const Code *code);

/* For fault.c, with interrupts masked, all on core 0. Each one makes a program that did something it
 * can't leave for code_run, as soon as the caller returns, and is false if no program is to blame:
 * then it is the kernel's crash. */

/* A fault of the processor. frame: IDF's RvExcFrame of what was running. */
bool code_fault(void *frame);

/* The guard says that sp passed the end of a stack, of the running program or, if an interrupt's
 * registers did it, perhaps of another one. */
bool code_overflow(void *frame);

/* FreeRTOS found the lowest bytes of its stack changed, as it takes the processor from t. */
bool code_stack_full(Thread *t);

/* Keeps the kernel's own code and constants from being written, on both cores. The rest of the PSRAM
 * can be written and run: programs are loaded there. With memory protection (PROTECT_PROGRAMS, which
 * the build sets to 0 or 1), from then on programs can run in user mode, on core 0. */
void protection_init(void);

/* All that comes before the kernel's first thread. Call it once, from app_main. */
void nano_init(void);

/* From then on an interrupt keeps up to 4 KB that arrived over the cable, for console_read, which
 * otherwise has only the 128 bytes of the port, and sends what console_send and link_write get.
 * Call it once, on core 0. */
void console_init(void);

/* From then on the button BOOT opens kshell. */
void button_init(void);

/* Finds the place of the image of /rom in the flash. Only at the start: it maps a part of the
 * flash for a moment (see rom.c). */
void rom_partition_find(void);

/* ---- The drivers, for the list in drivers.c and for those above them ---- */

extern I2cDriver i2c_bus_driver;
extern RtcDriver rtc_driver;
extern NvramDriver nvram_driver;
extern SoundDriver sound_driver;
extern GraphicsDriver graphics_driver;
extern NetworkDriver network_driver;

/* Once, before drivers_start. */
void i2c_bus_init(void);
void rtc_driver_init(void); /* IDF has an rtc_init */
void nvram_init(void);
void sound_driver_init(void);
void graphics_init(void);
void network_init(void);

/* i2c_exchange, for the drivers of the chips on the bus. From threads only; many at once take
 * turns. ERROR_GONE while i2c_bus is stopped. */
Error i2c_bus_exchange(uint8_t address, const void *out, size_t out_size, void *in,
                       size_t in_size);

#define CODEC_ADDRESS 0x18 /* the sound chip, on that bus */
#define MONITOR_ADDRESS 0x50 /* the monitor's description, the EDID */

/* ---- Threads and crashes ---- */

/* thread_create, with the stack of a further thread, whose memory, if it isn't given, is then the
 * thread's: also freed if there is no thread. */
Thread *thread_create_with(const char *name, void (*run)(void *), void *arg, size_t stack, int priority,
                           ProgramStack program_stack);

/* Frees the memory of the threads that have ended. */
void threads_free_ended(void);

/* The first living thread that is wanted, or NULL. With interrupts masked, on core 0. */
Thread *threads_find(bool (*wanted)(const Thread *));

/* Switches the speaker off. For threads_freeze only. */
void sound_silence_crashed(void);

/* True from the start of threads_freeze: no lock may be taken any more. */
bool threads_frozen(void);

/* Only for the tests: called once the message is on the screen: after a kernel crash the reason, before the wait
 * for a key, or that the power can be turned off. NULL: nothing. */
extern void (*message_shown_for_test)(void);

/* Set by fault.c when a fault ends in a kernel crash: the registers at that moment (IDF's
 * RvExcFrame). Otherwise NULL. */
extern const void *fault_registers;

/* load.c. Code that was written as data: from here on it can run. Both must be multiples of AREA_ALIGNMENT. */
void code_make_runnable(void *start, size_t size);

/* test-load.c. The first: whether the restart that comes now starts only the PC link. The second: at each start. */
void start_empty_next(bool empty);
void start_empty_read(void);

#endif
