/* The Queue of the kernel's utilities. */
#include "utilities/queue.h"

#include "kernel.h"
#include "test.h"

typedef struct {
    int number;
    char letter;
} Item;

static bool takes(Queue *q, int number)
{
    Item item = { 0 };

    return queue_take(q, &item) && item.number == number && item.letter == 'a' + number % 26;
}

static bool adds(Queue *q, int number)
{
    return queue_add(q, &(Item){ .number = number, .letter = (char)('a' + number % 26) });
}

void kernel_main(void)
{
    Item memory[4], after = { .number = 77 };
    Queue q;

    memory[3] = after;
    queue_init(&q, memory, sizeof memory[0], 3);
    CHECK(q.count == 0 && !queue_take(&q, &after) && after.number == 77);
    CHECK(adds(&q, 1) && adds(&q, 2) && adds(&q, 3) && !adds(&q, 4) && q.count == 3);
    CHECK(takes(&q, 1) && adds(&q, 5));
    CHECK(queue_take(&q, NULL)); /* the 2 */
    CHECK(takes(&q, 3) && takes(&q, 5) && !queue_take(&q, NULL));
    for (int i = 0; i < 100; i++) /* round and round, with 1 or 2 in it */
        CHECK(adds(&q, i) && (i == 0 || takes(&q, i - 1)));
    CHECK(q.count == 1 && memory[3].number == 77);
    test_end();
}
