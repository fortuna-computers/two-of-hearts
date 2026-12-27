/* Two sides of a PC link that send messages, pause and take their time, over a line that flips
 * bits, loses and adds bytes, and loses whole stretches. A message must arrive once, in order and
 * equal. Many runs, each from a number that is printed when it fails:
 *   TEST_CASE=<number>     only that run
 *   TEST_SECONDS=<seconds> how long the runs go on, instead of 2 */
#include <stdlib.h>

#include "../kernel/pc-link-line.h"

#define RUN_US (20 * SECOND) /* of the invented clock */

/* How often something happens to the line, for each million bytes. */
static const unsigned rates[] = { 0, 10, 100, 1000, 10000 };
#define RATES (sizeof rates / sizeof rates[0])
/* Up to this one no connection may close by silence. The PC takes a pause whose packet was lost for
 * silence, so there they are short. */
#define SURE_RATE 100
#define SHORT_PAUSE_US (2 * SECOND)

static uint64_t state;
static unsigned rate;
static size_t good_bytes; /* until the next change */
static uint64_t paused_us;

/* xorshift64*: the same numbers on every PC. */
static uint32_t random_below(uint32_t limit)
{
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    return (uint32_t)((state * 0x2545f4914f6cdd1dull) >> 32) % limit;
}

static void damage_byte(OnTheWay *w, size_t i)
{
    size_t lost;

    switch (random_below(4)) {
    case 0:
        w->bytes[i] ^= (uint8_t)(1 << random_below(8));
        break;
    case 1:
        w->size--;
        memmove(w->bytes + i, w->bytes + i + 1, w->size - i);
        break;
    case 2:
        if (w->size == sizeof w->bytes)
            break;
        memmove(w->bytes + i + 1, w->bytes + i, w->size - i);
        w->bytes[i] = (uint8_t)random_below(256);
        w->size++;
        break;
    case 3:
        lost = 1 + random_below((uint32_t)(w->size - i));
        w->size -= lost;
        memmove(w->bytes + i, w->bytes + i + lost, w->size - i);
        break;
    }
}

static void spoil(ConnectionSide from, const PacketHeader *h, OnTheWay *w)
{
    size_t i = 0;

    (void)from, (void)h;
    while (rate > 0 && good_bytes < w->size - i) {
        i += good_bytes;
        damage_byte(w, i);
        good_bytes = random_below(2 * 1000000 / rate);
    }
    if (rate > 0)
        good_bytes -= w->size - i;
    /* Sometimes the rest is on the line only later. */
    l->delay_us = random_below(10) ? random_below(3000) : random_below(100000);
}

static void resume(void)
{
    connection_resume(conn(BOARD), l->now_us);
    l->side[BOARD].deaf = false;
}

/* What the two callers do, changed now and then. */
static void change_something(void)
{
    ConnectionSide side = (ConnectionSide)random_below(2);

    switch (random_below(5)) {
    case 0:
        l->side[side].takes = !l->side[side].takes;
        break;
    case 1:
    case 2:
        l->side[side].to_send += random_below(30);
        break;
    case 3:
        if (!conn(BOARD)->our_pause)
            paused_us = l->now_us;
        connection_pause(conn(BOARD));
        l->side[BOARD].deaf = random_below(2);
        break;
    case 4:
        resume();
        break;
    }
}

static bool one_run(uint64_t number)
{
    uint64_t end_us;
    bool ok;

    state = number * 0x9e3779b97f4a7c15ull + 1;
    rate = rates[number % RATES];
    good_bytes = rate ? random_below(2 * 1000000 / rate) : 0;
    line_init();
    l->spoil = spoil;
    line_open(1 + random_below(1000000));
    end_us = l->now_us + RUN_US;
    while (l->now_us < end_us) {
        run(random_below(400) * MS);
        change_something();
        if (rate <= SURE_RATE && l->now_us > paused_us + SHORT_PAUSE_US)
            resume();
    }

    /* Now all that is left must arrive, however bad the line was, if it is still there. */
    for (ConnectionSide i = PC; i <= BOARD; i++)
        l->side[i].takes = true;
    resume();
    if (rate > SURE_RATE)
        l->spoil = NULL;
    run(6 * SECOND); /* and a side that is alone notices it */
    for (int i = 0; i < 60 && !all_arrived(); i++)
        run(SECOND);

    ok = l->side[PC].wrong == 0 && l->side[BOARD].wrong == 0;
    if (conn(PC)->state == CONNECTION_CLOSED && conn(BOARD)->state == CONNECTION_CLOSED)
        ok = ok && rate > SURE_RATE;
    else
        ok = ok && all_arrived() && conn(PC)->state == CONNECTION_OPEN &&
             conn(BOARD)->state == CONNECTION_OPEN;
    if (!ok) {
        printf("TEST_CASE=%llu failed: %u changes in a million bytes\n",
               (unsigned long long)number, rate);
        for (ConnectionSide i = PC; i <= BOARD; i++)
            printf("  %s: state %d, end %d, sent %u of %u, took %u, %u wrong\n",
                   i == PC ? "PC" : "board", conn(i)->state, conn(i)->end, l->side[i].sent,
                   l->side[i].to_send, l->side[i].taken, l->side[i].wrong);
    }
    return ok;
}

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE"), *seconds = getenv("TEST_SECONDS");
    uint64_t end_us = time_now_us() + (seconds ? strtoull(seconds, NULL, 10) : 2) * SECOND;
    unsigned resent = 0, closed = 0, failed = 0, runs = 0;
    uint64_t number;

    l = mem_alloc(sizeof *l);
    CHECK(l != NULL);
    if (!l)
        test_end();
    random_bytes(&number, sizeof number);
    if (wanted)
        number = strtoull(wanted, NULL, 10);
    do {
        failed += !one_run(number++);
        runs++;
        resent += conn(PC)->resent + conn(BOARD)->resent;
        closed += conn(PC)->state == CONNECTION_CLOSED;
    } while (!wanted && failed < 5 && time_now_us() < end_us);
    printf("%u runs, %u messages sent again, %u connections closed by silence\n", runs, resent,
           closed);
    CHECK(failed == 0);
    mem_free(l);
    test_end();
}
