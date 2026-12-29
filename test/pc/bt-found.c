/* platform/nano/bt-found.c: what a search on the Nano heard, put together by address. */
#include "bt.h"
#include "test.h"

#define SECOND 1000000ull

static uint64_t now_us = SECOND;
static BluetoothPeer peer; /* the last one reported */

static BtPiece make_piece(int number, const void *data, size_t size)
{
    BtPiece p = { .address = { .bytes = { 1, 2, 3, 4, (uint8_t)(number >> 8), (uint8_t)number } },
                  .signal = -50,
                  .size = (uint8_t)size };

    CHECK(size <= BT_PIECE_MAX);
    memcpy(p.data, data, size);
    return p;
}

static bool add(const BtPiece *p)
{
    memset(&peer, 0xEE, sizeof peer);
    return bt_found_add(p, now_us, &peer);
}

/* The data of a piece is written as a text, without its last zero. */
#define HEAR(number, text) add((BtPiece[]){ make_piece(number, text, sizeof text - 1) })

#define PAIRING_MODE "\x02\x01\x06"
#define NOT_PAIRING_MODE "\x02\x01\x04"
#define KEYBOARD "\x03\x19\xC1\x03"
#define MOUSE "\x03\x19\xC2\x03"
#define HID_SERVICE "\x05\x03\x0F\x18\x12\x18"
#define NAME "\x06\x09" "Rii 1"

static void test_order(void)
{
    bt_found_clear();
    CHECK(HEAR(1, PAIRING_MODE));
    CHECK(peer.name[0] == '\0' && peer.kind == BLUETOOTH_OTHER && peer.signal == -50);
    CHECK(peer.address.bytes[0] == 1 && peer.address.bytes[5] == 1 && !peer.address.random);
    CHECK(HEAR(1, NAME));
    CHECK(strcmp(peer.name, "Rii 1") == 0 && peer.kind == BLUETOOTH_OTHER);
    CHECK(HEAR(1, KEYBOARD));
    CHECK(strcmp(peer.name, "Rii 1") == 0 && peer.kind == BLUETOOTH_KEYBOARD);
    CHECK(!HEAR(1, PAIRING_MODE KEYBOARD));

    /* Nothing until the pairing mode, and then all at once. */
    CHECK(!HEAR(2, NAME));
    CHECK(!HEAR(2, MOUSE));
    CHECK(HEAR(2, PAIRING_MODE));
    CHECK(strcmp(peer.name, "Rii 1") == 0 && peer.kind == BLUETOOTH_MOUSE);

    /* The same address, but made up by the peer, is another one. */
    BtPiece p = make_piece(2, PAIRING_MODE, 3);
    p.address.random = true;
    CHECK(add(&p) && peer.address.random && peer.name[0] == '\0');

    bt_found_clear();
    CHECK(HEAR(1, PAIRING_MODE) && peer.name[0] == '\0' && peer.kind == BLUETOOTH_OTHER);
}

static void test_kinds(void)
{
    bt_found_clear();
    CHECK(HEAR(1, PAIRING_MODE HID_SERVICE) && peer.kind == BLUETOOTH_KEYBOARD);
    CHECK(HEAR(1, MOUSE) && peer.kind == BLUETOOTH_MOUSE); /* it knows better */
    CHECK(HEAR(2, PAIRING_MODE MOUSE HID_SERVICE) && peer.kind == BLUETOOTH_MOUSE);
    CHECK(HEAR(3, PAIRING_MODE "\x03\x19\xC4\x03" HID_SERVICE) && peer.kind == BLUETOOTH_OTHER);
    CHECK(HEAR(4, PAIRING_MODE "\x03\x02\x0F\x18") && peer.kind == BLUETOOTH_OTHER);
}

static void test_pairing_mode(void)
{
    bt_found_clear();
    CHECK(HEAR(1, "\x02\x01\x05")); /* only for a limited time */
    now_us += 2 * SECOND;
    CHECK(!HEAR(1, NOT_PAIRING_MODE));
    CHECK(!HEAR(1, NAME));
    CHECK(HEAR(1, PAIRING_MODE) && strcmp(peer.name, "Rii 1") == 0);
}

static void test_signal(void)
{
    BtPiece p = make_piece(1, PAIRING_MODE, 3);

    bt_found_clear();
    p.signal = 0;
    CHECK(add(&p) && peer.signal == 0);
    p.signal = -70;
    CHECK(!add(&p)); /* not more than once a second */
    p.signal = -50;
    now_us += SECOND - 1;
    CHECK(!add(&p));
    now_us += 1;
    p.signal = 0; /* not measured, so it doesn't count */
    CHECK(add(&p) && peer.signal == -60);

    /* All of the second, rounded, and nothing from before it. */
    int signals[] = { -40, -41, -41 };
    for (int i = 0; i < 3; i++) {
        p.signal = (int8_t)signals[i];
        now_us += SECOND / 3 + 1;
        CHECK(add(&p) == (i == 2));
    }
    CHECK(peer.signal == -41);

    /* What came before a silence is too old. */
    p.signal = -30;
    CHECK(!add(&p));
    now_us += SECOND + 1;
    p.signal = -80;
    CHECK(add(&p) && peer.signal == -80);

    /* News doesn't wait for the second. */
    CHECK(!add(&p));
    p = make_piece(1, NAME, sizeof NAME - 1);
    p.signal = -60;
    CHECK(add(&p) && peer.signal == -70);

    /* The very lowest, many times, and none measured. */
    p.signal = -128;
    for (int i = 0; i < 1000; i++)
        CHECK(!add(&p));
    now_us += SECOND;
    CHECK(add(&p) && peer.signal == -128);
    p.signal = 0;
    now_us += SECOND;
    CHECK(add(&p) && peer.signal == 0);
}

static void test_names(void)
{
    bt_found_clear();
    CHECK(HEAR(1, PAIRING_MODE "\x04\x08" "Rii"));
    CHECK(strcmp(peer.name, "Rii") == 0);
    CHECK(HEAR(1, NAME) && strcmp(peer.name, "Rii 1") == 0);
    CHECK(!HEAR(1, "\x04\x08" "Rii")); /* the short one no longer counts */
    CHECK(HEAR(1, "\x04\x09" "New") && strcmp(peer.name, "New") == 0);
}

static void check_copy(const char *from, size_t size, const char *wanted)
{
    char to[48];

    memset(to, 'x', sizeof to);
    bt_copy_name(to, size, (const uint8_t *)from, strlen(from));
    CHECK(strcmp(to, wanted) == 0);
}

static void test_copy(void)
{
    check_copy("abc", 48, "abc");
    check_copy("abc", 4, "abc");
    check_copy("abc", 3, "ab");
    check_copy("", 48, "");
    check_copy("a\u00E9b", 48, "a\u00E9b");
    check_copy("a\u00E9b", 4, "a\u00E9");
    check_copy("a\u00E9b", 3, "a"); /* never half a character */
    check_copy("\u20AC\U0001F600", 8, "\u20AC\U0001F600");
    check_copy("\u20AC\U0001F600", 7, "\u20AC");
    check_copy("a\xE2\x82", 48, "a"); /* cut by the peer */
    check_copy("a\xE2\x82z", 48, "a?z");
    check_copy("\xFF\x80z\xC3", 48, "??z");
    check_copy("a\nb\x7F", 48, "a b ");

    char to[48];
    bt_copy_name(to, sizeof to, (const uint8_t *)"ab\0cd", 5);
    CHECK(strcmp(to, "ab") == 0);

    char lengthy[100], cut[48];
    memset(lengthy, 'n', sizeof lengthy);
    bt_copy_name(cut, sizeof cut, (const uint8_t *)lengthy, sizeof lengthy);
    CHECK(strlen(cut) == 47);
}

static void test_broken(void)
{
    bt_found_clear();
    CHECK(!HEAR(1, ""));
    CHECK(HEAR(1, PAIRING_MODE "\x09\x09" "abc")); /* longer than the piece */
    CHECK(peer.name[0] == '\0');
    CHECK(!HEAR(1, "\x01\x19"));         /* without data */
    CHECK(!HEAR(1, "\x02\x19\xC1"));     /* half a number */
    CHECK(!HEAR(1, "\x04\x03\x0F\x18\x12"));
    CHECK(!HEAR(1, "\x00" NAME));        /* 0 ends it */
    CHECK(!HEAR(1, "\x05"));
    CHECK(!HEAR(2, "\x01\x01"));

    /* Anything at all: only a text and a kind that make sense come out. */
    for (int i = 0; i < 200000; i++) {
        uint8_t data[BT_PIECE_MAX];
        random_bytes(data, sizeof data);
        if (i % 2)
            memcpy(data, PAIRING_MODE, 3);
        if (i % 4 == 3) {
            data[3] = data[3] % 27 + 1;
            data[4] = 0x09;
        }
        BtPiece p = make_piece(i % 100, data, sizeof data);
        p.size = data[30] % 40; /* also more than there is */
        if (add(&p) && (strnlen(peer.name, sizeof peer.name) == sizeof peer.name ||
                        peer.kind > BLUETOOTH_OTHER)) {
            CHECK(!"a wrong peer");
            break;
        }
    }
}

static void test_many(void)
{
    bt_found_clear();
    for (int i = 0; i < 64; i++) {
        now_us++;
        CHECK(HEAR(i, PAIRING_MODE NAME));
    }
    now_us++;
    CHECK(!HEAR(0, PAIRING_MODE)); /* now 1 is the one silent for longest */
    now_us++;
    CHECK(HEAR(64, PAIRING_MODE) && peer.name[0] == '\0');
    CHECK(!HEAR(0, PAIRING_MODE));
    CHECK(!HEAR(2, PAIRING_MODE));
    CHECK(!HEAR(63, PAIRING_MODE));
    CHECK(!HEAR(64, PAIRING_MODE));
    CHECK(HEAR(1, PAIRING_MODE) && peer.name[0] == '\0'); /* as a new one */
}

void kernel_main(void)
{
    test_order();
    test_kinds();
    test_pairing_mode();
    test_signal();
    test_names();
    test_copy();
    test_broken();
    test_many();
    test_end();
}
