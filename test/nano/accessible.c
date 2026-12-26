/* mem_accessible on the whole map of the memory: what it allows must really work, or the board
 * crashes here; the registers it must refuse. */
#include "freertos/FreeRTOS.h"
#include "kernel.h"
#include "soc/soc.h"
#include "test.h"

#define STEP 4096u

static void test_registers_refused(void)
{
    static const struct {
        uintptr_t start, end;
    } registers[] = {
        { SOC_PERIPHERAL_LOW, SOC_PERIPHERAL_HIGH },
        { SOC_LP_PERIPH_LOW, SOC_LP_PERIPH_HIGH },
        { SOC_CPU_SUBSYSTEM_LOW, SOC_CPU_SUBSYSTEM_HIGH },
        { CPU_PERIPH_LOW, CPU_PERIPH_HIGH },
    };

    for (size_t i = 0; i < sizeof registers / sizeof registers[0]; i++)
        for (uintptr_t p = registers[i].start; p < registers[i].end; p += STEP)
            CHECK(!mem_accessible((const void *)p, 4, false));
}

static void test_allowed_works(void)
{
    unsigned read = 0, written = 0;
    uintptr_t p = 0;

    do {
        volatile uint32_t *word = (volatile uint32_t *)p;

        if (mem_accessible((const void *)p, 4, false)) {
            (void)*word;
            read++;
        }
        if (mem_accessible((const void *)p, 4, true)) {
            /* The same value, with nothing of this core in between. */
            UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
            *word = *word;
            portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
            written++;
        }
        p += STEP;
    } while (p != 0);

    char text[80];
    snprintf(text, sizeof text, "%u KB to read, %u KB to write\n", read * 4, written * 4);
    test_print(text);
    CHECK(read * 4 > 32000);
    CHECK(written < read);
}

void kernel_main(void)
{
    test_registers_refused();
    test_allowed_works();
    test_end();
}
