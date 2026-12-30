/* The PC link's connection, over a line that loses or damages what each test says. */
#include "pc-link-line.h"

#define ID 0x12345678

static bool both(ConnectionState state)
{
    return conn(PC)->state == state && conn(BOARD)->state == state;
}

static bool both_ended(ConnectionEnd end)
{
    return both(CONNECTION_CLOSED) && conn(PC)->end == end && conn(BOARD)->end == end;
}

static void opened(void)
{
    line_init();
    line_open(ID);
    run(10 * MS);
    CHECK(both(CONNECTION_OPEN));
}

/* ---- What happens to one packet, or a few ---- */

typedef struct {
    ConnectionSide from;
    uint8_t type;
    uint32_t number;
    bool any_number;
    unsigned times;
    bool damage; /* or lose */
} Loss;

static Loss losses[3];

static void lose(ConnectionSide from, const PacketHeader *h, OnTheWay *w)
{
    for (size_t i = 0; i < sizeof losses / sizeof losses[0]; i++) {
        Loss *loss = &losses[i];
        if (loss->times == 0 || loss->from != from || loss->type != h->type ||
            (!loss->any_number && loss->number != h->number))
            continue;
        loss->times--;
        if (loss->damage)
            w->bytes[w->size / 2] ^= 0x55;
        else
            w->size = 0;
        return;
    }
}

static void will_lose(Loss a, Loss b, Loss c)
{
    losses[0] = a;
    losses[1] = b;
    losses[2] = c;
    l->spoil = lose;
}

static bool lost_all(void)
{
    return losses[0].times + losses[1].times + losses[2].times == 0;
}

#define NO_LOSS ((Loss){ 0 })

/* ---- Opening ---- */

static void test_open(void)
{
    line_init();
    CHECK(both_ended(CONNECTION_NEVER_OPENED));
    line_open(ID);
    CHECK(conn(PC)->state == CONNECTION_OPENING);
    CHECK(!connection_send(conn(PC), "early", 5));
    run(2 * MS);
    CHECK(both(CONNECTION_OPEN) && conn(BOARD)->id == ID);
    CHECK(l->side[PC].packets[HELLO] == 1 && l->side[BOARD].packets[WELCOME] == 1);
}

static void test_open_with_losses(void)
{
    line_init();
    will_lose((Loss){ PC, HELLO, 0, .times = 1 }, NO_LOSS, NO_LOSS);
    line_open(ID);
    run(199 * MS);
    CHECK(conn(PC)->state == CONNECTION_OPENING && conn(BOARD)->state == CONNECTION_CLOSED);
    run(3 * MS);
    CHECK(both(CONNECTION_OPEN));

    /* The board already sends, and what the PC ignores meanwhile comes again. */
    line_init();
    will_lose((Loss){ BOARD, WELCOME, 0, .times = 1 }, NO_LOSS, NO_LOSS);
    l->side[BOARD].to_send = 5;
    line_open(ID);
    run(199 * MS);
    CHECK(conn(PC)->state == CONNECTION_OPENING && conn(BOARD)->state == CONNECTION_OPEN);
    run(SECOND);
    CHECK(both(CONNECTION_OPEN) && all_arrived());
    CHECK(l->side[PC].packets[HELLO] == 2 && l->side[BOARD].packets[WELCOME] == 2);
}

static void test_nobody_there(void)
{
    line_init();
    l->cut = true;
    line_open(ID);
    run(4900 * MS);
    CHECK(conn(PC)->state == CONNECTION_OPENING && l->side[PC].packets[HELLO] == 25);
    run(100 * MS);
    CHECK(conn(PC)->state == CONNECTION_CLOSED && conn(PC)->end == CONNECTION_SILENT);
}

static void test_board_waits(void)
{
    line_init();
    run(10 * SECOND);
    for (int type = HELLO; type <= CONTROL; type++)
        CHECK(l->side[BOARD].packets[type] == 0);
}

/* Gives a side a packet of ours, as if the other had sent it. */
static void hand(ConnectionSide to, uint32_t id, uint8_t type, uint32_t number, uint32_t confirmed,
                 const void *data, size_t size)
{
    static uint8_t packet[PACKET_SIZE_MAX];
    PacketHeader h = { type, id, number, confirmed };

    size = packet_build(&h, data, size, packet);
    connection_received(conn(to), packet, size, l->now_us);
}

static const uint8_t zero[4], one[4] = { 1 }, two[4] = { 2 }, seven[4] = { 7 },
                     our_version[4] = { CONNECTION_VERSION };

static void test_other_version(void)
{
    static uint8_t expected[PACKET_SIZE_MAX];
    PacketHeader refused = { REFUSED, 99, 0, 0 };
    const void *bytes;
    size_t size;

    /* The board closes what it had. */
    opened();
    hand(BOARD, 99, HELLO, 0, 0, one, 4);
    CHECK(conn(BOARD)->state == CONNECTION_CLOSED);
    CHECK(conn(BOARD)->end == CONNECTION_OTHER_VERSION && conn(BOARD)->other_version == 1);
    size = connection_next(conn(BOARD), &bytes, l->now_us);
    CHECK(size == packet_build(&refused, our_version, 4, expected));
    CHECK(size > 0 && memcmp(bytes, expected, size) == 0);
    CHECK(connection_next(conn(BOARD), &bytes, l->now_us + 10 * SECOND) == 0);

    line_init();
    line_open(ID);
    hand(PC, ID, REFUSED, 0, 0, one, 4);
    CHECK(conn(PC)->state == CONNECTION_CLOSED);
    CHECK(conn(PC)->end == CONNECTION_OTHER_VERSION && conn(PC)->other_version == 1);
}

/* ---- Messages ---- */

static void test_many(void)
{
    opened();
    l->side[PC].to_send = l->side[BOARD].to_send = 100;
    run(SECOND);
    CHECK(all_arrived());
    CHECK(conn(PC)->resent == 0 && conn(BOARD)->resent == 0);
}

static void test_full(void)
{
    opened();
    l->side[BOARD].takes = false;
    for (int i = 0; i < CONNECTION_MESSAGES; i++)
        CHECK(connection_send(conn(PC), "x", 1));
    CHECK(!connection_send(conn(PC), "x", 1));
    run(20 * MS);
    CHECK(!connection_send(conn(PC), "x", 1));
    connection_taken(conn(BOARD));
    run(20 * MS);
    CHECK(connection_send(conn(PC), "x", 1));
    CHECK(!connection_send(conn(PC), "x", 1));

    opened();
    CHECK(!connection_send(conn(PC), l->data, PACKET_DATA_MAX + 1));
    CHECK(connection_send(conn(PC), l->data, PACKET_DATA_MAX));
}

static void test_slow_receiver(void)
{
    opened();
    l->side[BOARD].takes = false;
    l->side[PC].to_send = 1;
    run(30 * SECOND);
    l->side[PC].to_send = 20; /* the ones after are new, not lost */
    run(30 * SECOND);
    CHECK(both(CONNECTION_OPEN));
    CHECK(conn(PC)->resent == 0 && conn(BOARD)->missed == 0);
    CHECK(l->side[PC].packets[CONTROL] > 250);
    l->side[BOARD].takes = true;
    run(SECOND);
    CHECK(all_arrived() && conn(PC)->resent == 0);
}

/* The answer to a question says nothing of what was sent after it. */
static void test_sent_after_question(void)
{
    opened();
    l->side[BOARD].takes = false;
    l->side[PC].to_send = 1;
    run(150 * MS);
    l->delay_us = 40 * MS;
    run(70 * MS);
    CHECK(l->side[PC].packets[CONTROL] == 1);
    l->side[PC].to_send = 2; /* on the way while the board answers */
    run(SECOND);
    l->side[BOARD].takes = true;
    run(SECOND);
    CHECK(all_arrived() && conn(PC)->resent == 0);
}

/* ---- Losses ---- */

/* 8 messages with these losses. How long until all have arrived, in ms. */
static unsigned recover(Loss a, Loss b, Loss c)
{
    unsigned ms = 0;

    opened();
    will_lose(a, b, c);
    l->side[PC].to_send = 8;
    while (!(all_arrived() && lost_all()) && ms < 3000) {
        run(MS);
        ms++;
    }
    CHECK(all_arrived() && lost_all());
    run(3 * SECOND);
    CHECK(both(CONNECTION_OPEN) && all_arrived());
    CHECK(conn(PC)->out.confirmed == 8);
    return ms;
}

static void test_losses(void)
{
    const Loss first = { PC, MESSAGE, 0, .times = 1 }, middle = { PC, MESSAGE, 4, .times = 1 },
               last = { PC, MESSAGE, 7, .times = 1 },
               confirm = { BOARD, CONFIRM, 0, .any_number = true, .times = 1 },
               status = { BOARD, STATUS, 0, .any_number = true, .times = 1 },
               question = { PC, CONTROL, ASK, .times = 1 };
    /* A lost one goes again with all that were on their way after it. */
    const unsigned from_first = CONNECTION_MESSAGES,
                   from_middle = CONNECTION_MESSAGES < 4 ? CONNECTION_MESSAGES : 4;
    Loss twice = middle, two_answers = status;

    twice.times = two_answers.times = 2;
    CHECK(recover(first, NO_LOSS, NO_LOSS) < 10);
    CHECK(conn(PC)->resent == from_first && conn(BOARD)->missed == 1);
    CHECK(recover(middle, NO_LOSS, NO_LOSS) < 10);
    CHECK(conn(PC)->resent == from_middle && conn(BOARD)->missed == 1);
    /* Nothing comes after it, so only the question finds it. */
    CHECK(recover(last, NO_LOSS, NO_LOSS) < 220);
    CHECK(conn(PC)->resent == 1 && conn(BOARD)->missed == 0);
    /* With all places taken nothing follows it either. */
    CHECK(recover(confirm, NO_LOSS, NO_LOSS) < 220);
    CHECK(conn(PC)->resent == 0);
    CHECK(recover(middle, status, NO_LOSS) < 220);
    CHECK(conn(PC)->resent == from_middle);
    CHECK(recover(last, question, NO_LOSS) < 420);
    CHECK(conn(PC)->resent == 1);
    CHECK(recover(last, status, NO_LOSS) < 420);
    CHECK(conn(PC)->resent == 1);
    CHECK(recover(middle, two_answers, NO_LOSS) < 420);
    CHECK(conn(PC)->resent == from_middle);
    CHECK(recover(twice, NO_LOSS, NO_LOSS) < 220);
    CHECK(conn(PC)->resent == 2 * from_middle);
}

static void test_damaged(void)
{
    const Loss damaged = { PC, MESSAGE, 0, .times = 1, .damage = true };

    CHECK(recover(damaged, NO_LOSS, NO_LOSS) < 10);
    CHECK(conn(PC)->resent == CONNECTION_MESSAGES && conn(BOARD)->missed == 1);
    CHECK(l->side[PC].packets[MESSAGE] == 8 + CONNECTION_MESSAGES);
    CHECK(conn(BOARD)->reader.damaged == 1);
}

/* ---- Silence and the end ---- */

static void test_idle(void)
{
    opened();
    run(10 * SECOND);
    CHECK(both(CONNECTION_OPEN));
    for (ConnectionSide i = PC; i <= BOARD; i++)
        CHECK(l->side[i].packets[CONFIRM] >= 9 && l->side[i].packets[CONFIRM] <= 10);
}

static void test_cut(void)
{
    opened();
    run(SECOND); /* both have just said that they are there */
    l->cut = true;
    run(4900 * MS);
    CHECK(both(CONNECTION_OPEN));
    run(200 * MS);
    CHECK(both_ended(CONNECTION_SILENT));

    /* One that reads late what had arrived. */
    opened();
    l->side[PC].asleep = true;
    run(4 * SECOND);
    l->side[BOARD].asleep = true;
    run(2 * SECOND);
    l->side[PC].asleep = l->side[BOARD].asleep = false;
    turn(PC);
    CHECK(conn(PC)->state == CONNECTION_OPEN);
}

static void test_goodbye(void)
{
    for (ConnectionSide i = PC; i <= BOARD; i++) {
        /* What arrived before it can be taken. */
        opened();
        l->side[i].to_send = 2;
        l->side[!i].takes = false;
        run(10 * MS);
        connection_close(conn(i));
        CHECK(conn(i)->state == CONNECTION_CLOSED);
        run(10 * MS);
        CHECK(both_ended(CONNECTION_SAID_GOODBYE));
        CHECK(!connection_send(conn(i), "x", 1) && !connection_send(conn(!i), "x", 1));
        l->side[!i].takes = true;
        run(10 * SECOND);
        CHECK(all_arrived());
        CHECK(l->side[i].packets[CONTROL] == 1 && l->side[!i].packets[CONTROL] == 0);

        /* Even paused, by itself or by the other. */
        for (ConnectionSide pauses = PC; pauses <= BOARD; pauses++) {
            opened();
            connection_pause(conn(pauses));
            run(10 * MS);
            CHECK(both(CONNECTION_PAUSED));
            connection_close(conn(i));
            run(10 * MS);
            CHECK(both_ended(CONNECTION_SAID_GOODBYE));
        }
    }

    /* Also what arrived before a silence. */
    opened();
    l->side[PC].to_send = 2;
    l->side[BOARD].takes = false;
    run(10 * MS);
    l->cut = true;
    run(6 * SECOND);
    CHECK(both_ended(CONNECTION_SILENT));
    l->side[BOARD].takes = true;
    run(MS);
    CHECK(all_arrived());
}

static void test_another_tool(void)
{
    opened();
    l->side[PC].to_send = l->side[BOARD].to_send = 30;
    l->side[BOARD].takes = false;
    run(3 * MS);
    l->delay_us = 5 * MS;
    run(MS);
    l->side[BOARD].takes = true;
    run(MS);
    CHECK(l->side[PC].way_count > 0 && conn(BOARD)->state == CONNECTION_OPEN);

    /* The counts start again, and a message of the first would be a wrong one. */
    line_open(ID + 1);
    run(SECOND);
    CHECK(both(CONNECTION_OPEN) && conn(BOARD)->id == ID + 1 && all_arrived());

    /* Those that arrived and nobody took go too. */
    opened();
    l->side[PC].to_send = 3;
    l->side[BOARD].takes = false;
    run(10 * MS);
    l->side[PC].to_send = 0;
    line_open(ID + 1);
    run(10 * MS);
    l->side[BOARD].takes = true;
    run(10 * MS);
    CHECK(both(CONNECTION_OPEN) && all_arrived());
}

/* ---- Pause ---- */

static void test_pause(void)
{
    unsigned before;

    opened();
    l->side[PC].to_send = l->side[BOARD].to_send = 60;
    run(5 * MS);
    for (int i = 0; i < 5 && conn(PC)->out.next_to_send == conn(BOARD)->in.expected; i++)
        run(MS);
    CHECK(conn(PC)->out.next_to_send > conn(BOARD)->in.expected); /* messages on the way */
    connection_pause(conn(BOARD));
    l->side[BOARD].deaf = true;
    run(10 * MS);
    CHECK(both(CONNECTION_PAUSED) && !all_arrived());
    before = l->side[PC].packets[MESSAGE] + l->side[PC].packets[CONFIRM];
    run(60 * SECOND);
    CHECK(both(CONNECTION_PAUSED));
    CHECK(l->side[PC].packets[MESSAGE] + l->side[PC].packets[CONFIRM] == before);

    l->side[BOARD].deaf = false;
    connection_resume(conn(BOARD), l->now_us);
    CHECK(conn(BOARD)->state == CONNECTION_OPEN);
    run(2 * MS);
    CHECK(both(CONNECTION_OPEN));
    run(SECOND);
    CHECK(all_arrived() && both(CONNECTION_OPEN) && conn(PC)->resent > 0);
}

static void test_pause_lost(void)
{
    opened();
    will_lose((Loss){ BOARD, CONTROL, PAUSE, .times = 1 }, NO_LOSS, NO_LOSS);
    connection_pause(conn(BOARD));
    l->side[BOARD].deaf = true;
    run(6 * SECOND);
    CHECK(lost_all() && conn(PC)->state == CONNECTION_CLOSED);
    CHECK(conn(PC)->end == CONNECTION_SILENT && conn(BOARD)->state == CONNECTION_PAUSED);
}

static void test_send_while_paused(void)
{
    opened();
    connection_pause(conn(BOARD));
    run(10 * MS);
    for (ConnectionSide i = PC; i <= BOARD; i++) {
        l->side[i].to_send = 10;
        run(10 * MS);
        CHECK(l->side[i].sent == CONNECTION_MESSAGES && l->side[i].packets[MESSAGE] == 0);
    }
    connection_resume(conn(BOARD), l->now_us);
    run(SECOND);
    CHECK(all_arrived());
}

static void test_both_paused(void)
{
    for (ConnectionSide first = PC; first <= BOARD; first++) {
        opened();
        connection_pause(conn(PC));
        connection_pause(conn(BOARD));
        run(10 * SECOND);
        CHECK(both(CONNECTION_PAUSED));
        connection_resume(conn(first), l->now_us);
        run(10 * SECOND);
        CHECK(both(CONNECTION_PAUSED)); /* the other one still is */
        connection_resume(conn(!first), l->now_us);
        run(10 * MS);
        l->side[PC].to_send = l->side[BOARD].to_send = 5;
        run(2 * SECOND);
        CHECK(both(CONNECTION_OPEN) && all_arrived());
    }
}

/* Kshell may be open before any PC tool comes. */
static void test_open_while_paused(void)
{
    line_init();
    connection_pause(conn(BOARD));
    line_open(ID);
    run(SECOND);
    CHECK(conn(PC)->state == CONNECTION_OPENING && conn(BOARD)->state == CONNECTION_PAUSED);
    CHECK(l->side[BOARD].packets[WELCOME] == 0);
    connection_resume(conn(BOARD), l->now_us);
    run(10 * MS);
    CHECK(both(CONNECTION_OPEN));
}

/* ---- The rest ---- */

static void test_text(void)
{
    opened();
    for (ConnectionSide i = PC; i <= BOARD; i++) {
        l->side[i].writes_text = true;
        l->side[i].to_send = 40;
    }
    run(SECOND);
    CHECK(all_arrived());
    for (ConnectionSide i = PC; i <= BOARD; i++) {
        CHECK(l->side[i].text_sent > 100);
        CHECK(l->side[!i].text_got == l->side[i].text_sent && l->side[!i].text_wrong == 0);
    }
}

/* The PC has sent 2 messages, which the board doesn't take, and nothing of the packet changes
 * that. */
static void ignores(uint32_t id, uint8_t type, uint32_t number, uint32_t confirmed,
                    const void *data, size_t size)
{
    hand(PC, id, type, number, confirmed, data, size);
    CHECK(conn(PC)->state == CONNECTION_OPEN && conn(PC)->id == ID);
    CHECK(conn(PC)->out.confirmed == 0 && conn(PC)->out.next_to_send == 2);
    CHECK(conn(PC)->in.expected == 0 && !conn(PC)->status_due);
}

static void test_ignored(void)
{
    uint64_t heard_us;

    opened();
    l->side[BOARD].takes = false;
    l->side[PC].to_send = 2;
    run(700 * MS);
    CHECK(conn(PC)->out.check == 3);
    heard_us = conn(PC)->heard_us;
    l->now_us += 10 * MS;

    /* These are no sign of life either. */
    ignores(ID, 0, 0, 1, NULL, 0);
    ignores(ID, 8, 0, 1, NULL, 0);
    ignores(ID, CONFIRM, 0, 1, one, 4);
    ignores(ID, STATUS, 0, 1, NULL, 0);
    ignores(ID, STATUS, 0, 1, zero, 3);
    ignores(ID, CONTROL, ASK, 1, NULL, 0);
    ignores(ID, CONTROL, PAUSE, 1, one, 4);
    ignores(ID, CONTROL, GOODBYE, 1, one, 4);
    ignores(ID, CONTROL, 0, 1, NULL, 0);
    ignores(ID, CONTROL, 4, 1, NULL, 0);
    ignores(ID, WELCOME, 0, 1, our_version, 3);
    ignores(ID, HELLO, 0, 1, our_version, 4); /* only the board gets them */
    ignores(ID + 1, HELLO, 0, 0, our_version, 4);
    ignores(ID + 1, MESSAGE, 0, 1, one, 4);
    ignores(ID + 1, CONTROL, GOODBYE, 1, NULL, 0);
    CHECK(conn(PC)->heard_us == heard_us);

    /* These are. */
    ignores(ID, CONFIRM, 0, 3, NULL, 0);
    ignores(ID, CONFIRM, 0, UINT32_MAX, NULL, 0);
    ignores(ID, STATUS, 1, 0, two, 4);
    ignores(ID, STATUS, 1, 0, seven, 4);
    ignores(ID, STATUS, 3, 0, zero, 4);
    CHECK(conn(PC)->heard_us == l->now_us);

    hand(BOARD, ID, HELLO, 0, 0, our_version, 3);
    hand(BOARD, ID, WELCOME, 0, 0, our_version, 4);
    CHECK(!conn(BOARD)->welcome_due);

    /* The one that isn't too old goes back. */
    hand(PC, ID, STATUS, 1, 0, zero, 4);
    CHECK(conn(PC)->out.next_to_send == 1);
}

void kernel_main(void)
{
    l = mem_alloc(sizeof *l);
    CHECK(l != NULL);
    if (l) {
        test_open();
        test_open_with_losses();
        test_nobody_there();
        test_board_waits();
        test_other_version();
        test_many();
        test_full();
        test_slow_receiver();
        test_sent_after_question();
        test_losses();
        test_damaged();
        test_idle();
        test_cut();
        test_goodbye();
        test_another_tool();
        test_pause();
        test_pause_lost();
        test_send_while_paused();
        test_both_paused();
        test_open_while_paused();
        test_text();
        test_ignored();
        mem_free(l);
    }
    test_end();
}
