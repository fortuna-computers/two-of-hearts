/* The pattern the kernel uses for what drivers deliver: a queue under an irq_lock, and a wake
 * after unlocking. */
#include "kernel.h"
#include "test.h"

#define SLOTS 8
#define NUMBERS 100000

static IrqLock queue_lock;
static int queue[SLOTS];
static int first, count;
static Thread *reader, *writer;

static bool put(int number)
{
    irq_lock(&queue_lock);
    bool room = count < SLOTS;
    if (room)
        queue[(first + count++) % SLOTS] = number;
    irq_unlock(&queue_lock);
    return room;
}

static bool get(int *number)
{
    irq_lock(&queue_lock);
    bool any = count > 0;
    if (any) {
        *number = queue[first];
        first = (first + 1) % SLOTS;
        count--;
    }
    irq_unlock(&queue_lock);
    return any;
}

static void write_numbers(void *arg)
{
    (void)arg;
    for (int i = 0; i < NUMBERS; i++) {
        while (!put(i))
            thread_sleep(FOREVER);
        thread_wake(reader);
    }
    /* Never ends: the reader may still wake it. */
    for (;;)
        thread_sleep(FOREVER);
}

void kernel_main(void)
{
    int wrong = 0;

    reader = thread_self();
    irq_lock_init(&queue_lock);
    writer = thread_create("writer", write_numbers, NULL, 4096, PRIORITY_NORMAL);
    CHECK(writer != NULL);
    if (!writer)
        test_end();

    for (int i = 0; i < NUMBERS; i++) {
        int number;
        while (!get(&number))
            thread_sleep(FOREVER);
        thread_wake(writer);
        if (number != i)
            wrong++;
    }
    CHECK(wrong == 0);

    int extra;
    CHECK(!get(&extra));
    test_end();
}
