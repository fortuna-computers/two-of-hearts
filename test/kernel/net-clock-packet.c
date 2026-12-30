/* The clock from the internet: the packets alone, and then one question of its thread, with the network of
 * network-driver.h, for its stack. The rest is in test/pc/net-clock.c. */
#include "settings-tests.h"

#include "network-driver.h"

#include "clock.h"
#include "module.h"
#include "net/net-clock.h"
#include "resolver.h"

#define SECOND INT64_C(1000000)
#define NTP_2026 0xed003780u /* 2026-01-01 */
#define NTP_DAY 0xeedec800u  /* 2026-12-30 */
#define UNIX_DAY INT64_C(1798588800)

static const uint8_t number[NTP_RANDOM_SIZE] = { 1, 2, 3, 4, 5, 6, 7, 8 };

/* ---- The packets ---- */

static void put_32(uint8_t *to, uint32_t value)
{
    for (int i = 0; i < 4; i++)
        to[i] = (uint8_t)(value >> (24 - 8 * i));
}

/* A right answer. The times are in seconds, and in parts of 2^32 of a second. */
static void make_answer(uint8_t packet[NTP_SIZE], const uint8_t *random, uint32_t received, uint32_t received_part,
                        uint32_t sent, uint32_t sent_part)
{
    memset(packet, 0, NTP_SIZE);
    packet[0] = 4 << 3 | 4;
    packet[1] = 2;
    memcpy(packet + 24, random, NTP_RANDOM_SIZE);
    put_32(packet + 32, received);
    put_32(packet + 36, received_part);
    put_32(packet + 40, sent);
    put_32(packet + 44, sent_part);
}

static void test_question(void)
{
    uint8_t packet[NTP_SIZE], expected[NTP_SIZE] = { [0] = 0x23 };

    memcpy(expected + 40, number, sizeof number);
    memset(packet, 0xff, sizeof packet);
    ntp_make_question(packet, number);
    CHECK(memcmp(packet, expected, sizeof packet) == 0);
}

/* With one byte changed, or -1. */
static const char *refusal(int at, uint8_t value, size_t size)
{
    uint8_t packet[NTP_SIZE];
    int64_t time = -1;

    make_answer(packet, number, NTP_DAY, 0, NTP_DAY, 0);
    if (at >= 0)
        packet[at] = value;
    const char *problem = ntp_read_answer(packet, size, number, 0, &time);
    CHECK(problem ? time == -1 : time == UNIX_DAY * SECOND);
    return problem ? problem : "";
}

static void test_refusals(void)
{
    CHECK(strcmp(refusal(-1, 0, NTP_SIZE), "") == 0);
    CHECK(strcmp(refusal(-1, 0, NTP_SIZE - 1), "the answer is too short") == 0);
    CHECK(strcmp(refusal(-1, 0, 0), "the answer is too short") == 0);
    CHECK(strcmp(refusal(0, 4 << 3 | 3, NTP_SIZE), "the answer isn't of a server") == 0);
    CHECK(strcmp(refusal(0, 4 << 3 | 5, NTP_SIZE), "the answer isn't of a server") == 0);
    CHECK(strcmp(refusal(24, 9, NTP_SIZE), "the answer is to another question") == 0);
    CHECK(strcmp(refusal(31, 9, NTP_SIZE), "the answer is to another question") == 0);
    CHECK(strcmp(refusal(1, 0, NTP_SIZE), "the server refuses to answer") == 0);
    CHECK(strcmp(refusal(1, 1, NTP_SIZE), "") == 0 && strcmp(refusal(1, 15, NTP_SIZE), "") == 0);
    CHECK(strcmp(refusal(1, 16, NTP_SIZE), "the server doesn't know the time") == 0);
    CHECK(strcmp(refusal(0, 3 << 6 | 4 << 3 | 4, NTP_SIZE), "the server doesn't know the time") == 0);
    CHECK(strcmp(refusal(0, 2 << 6 | 4 << 3 | 4, NTP_SIZE), "") == 0); /* a leap second comes */
}

/* The time that this answer gives, or -1. */
static int64_t time_of(uint32_t received, uint32_t received_part, uint32_t sent, uint32_t sent_part, uint64_t waited)
{
    uint8_t packet[NTP_SIZE];
    int64_t time;

    make_answer(packet, number, received, received_part, sent, sent_part);
    return ntp_read_answer(packet, sizeof packet, number, waited, &time) ? -1 : time;
}

static void test_times(void)
{
    const int64_t year_2036 = INT64_C(2085978496); /* when the seconds begin again from 0 */

    CHECK(time_of(NTP_2026, 0, NTP_2026, 0, 0) == -1);
    CHECK(time_of(NTP_2026, 0, NTP_2026 + 1, 0, 0) == CLOCK_UNKNOWN + SECOND);
    CHECK(time_of(0x80000000u, 0, 0x80000000u, 0, 0) == -1); /* 1968 */
    CHECK(time_of(0xffffffffu, 0x80000000u, 0xffffffffu, 0x80000000u, 0) == (year_2036 - 1) * SECOND + 500000);
    CHECK(time_of(0, 0, 0, 0, 0) == year_2036 * SECOND);
    CHECK(time_of(0xffffffffu, 0, 1, 0, 4 * SECOND) == (year_2036 + 2) * SECOND); /* 2 s in the server, 2 s on the way */

    /* 100 ms on the way there and back, and 250 ms in the server. */
    CHECK(time_of(NTP_DAY, 0, NTP_DAY, 0x40000000u, 350000) == UNIX_DAY * SECOND + 250000 + 50000);
    /* A server that says it took longer than we waited, or answered before it was asked. */
    CHECK(time_of(NTP_DAY, 0, NTP_DAY + 9, 0, 100000) == (UNIX_DAY + 9) * SECOND + 50000);
    CHECK(time_of(NTP_DAY + 9, 0, NTP_DAY, 0, 100000) == UNIX_DAY * SECOND + 50000);
}

/* ---- The thread ---- */

static bool clock_is_trusted(Database *clock)
{
    bool trusted = false;

    CHECK(db_get_bool(clock, "trusted", &trusted) == OK);
    return trusted;
}

/* The port from which the question was sent, or 0. *question: its random number. */
static uint16_t asked_from(uint8_t question[NTP_RANDOM_SIZE])
{
    uint16_t port = 0;

    lock(&fake_lock);
    for (int i = 0; i < SLOTS; i++)
        if (fakes[i].open && fakes[i].udp && fakes[i].sent > 0) {
            CHECK(fakes[i].sent_size == NTP_SIZE && fakes[i].sent_to.port == 123);
            memcpy(question, fakes[i].sent_start + 40, NTP_RANDOM_SIZE);
            port = fakes[i].port;
        }
    unlock(&fake_lock);
    return port;
}

static void test_thread(void)
{
    uint8_t question[NTP_RANDOM_SIZE], packet[NTP_SIZE];
    uint16_t port = 0;
    int64_t now = 0;
    static ThreadInfo list[32];
    bool found = false;
    Database *settings = open_db("/net/settings", OPEN_WRITE), *clock = open_db("/dev/clock", OPEN_READ);

    CHECK(db_set_text(settings, "clock_server", "slow") == OK && db_close(settings) == OK);
    WAIT_SOON(tells("name=two-of-hearts ethernet=automatic ")); /* which takes the address away */
    CHECK(was_told("name=two-of-hearts ethernet=automatic "));
    set_ethernet(true);
    thread_sleep(50);
    CHECK(asked_from(question) == 0 && !clock_is_trusted(clock)); /* an empty start asks nobody */
    net_clock_turn_on();
    WAIT_SOON((port = asked_from(question)));
    CHECK(port);
    if (!port)
        test_end();
    make_answer(packet, question, NTP_DAY, 0, NTP_DAY, 0);
    arrive_udp(port, SILENT, 123, packet, sizeof packet);
    WAIT_SOON(clock_is_trusted(clock) && logged("clock: set by slow, ") == 1);
    CHECK(clock_is_trusted(clock) && logged("clock: set by slow, ") == 1);
    CHECK(db_get_int(clock, "time_us", &now) == OK);
    CHECK(now >= UNIX_DAY * SECOND && now < UNIX_DAY * SECOND + (int64_t)SOON_US);
    CHECK(db_close(clock) == OK);

    size_t count = threads_list(list, 32);
    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(list[i].name, "net-clock") == 0) {
            found = true;
            log_info("test", "net-clock used %u of the %u bytes of its stack", (unsigned)list[i].stack_used,
                     (unsigned)list[i].stack);
            CHECK(list[i].stack_used <= list[i].stack * 3 / 4);
        }
    CHECK(found);
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    test_question();
    test_refusals();
    test_times();
    resolver_init();
    modules_init();
    drivers_start(fake_drivers);
    settings_start(); /* without a card */
    test_thread();
    drivers_stop();
    test_end();
}
