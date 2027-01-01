/* The PC link's packets: building them, and finding them again among text and damage. */
#include "pc-link/packet.h"

#include "crc32.h"
#include "test.h"

#define WANTED_MAX 4
#define HEADER_AND_CRC 17
#define MS 1000ull

typedef struct {
    PacketHeader header;
    const void *data;
    size_t size;
} Packet;

/* What the reader handed over. In order there is a letter for each packet, "a" for the first of
 * those wanted, "?" for one that isn't, and one "-" for each stretch of text. */
typedef struct {
    PacketReader reader;
    Packet wanted[WANTED_MAX];
    char order[32];
    size_t order_size;
    char text[8192];
    size_t text_size;
    uint8_t line[3 * PACKET_SIZE_MAX]; /* what is on the cable */
    size_t line_size;
    uint8_t data[PACKET_DATA_MAX];
} Bench;

static Bench *b;

static void note(char what)
{
    if (what == '-' && b->order_size > 0 && b->order[b->order_size - 1] == '-')
        return;
    if (b->order_size < sizeof b->order - 1)
        b->order[b->order_size++] = what;
}

static bool same_packet(const Packet *p, const PacketHeader *h, const void *data, size_t size)
{
    return p->header.type == h->type && p->header.connection == h->connection &&
           p->header.number == h->number && p->header.confirmed == h->confirmed &&
           p->size == size && (size == 0 || memcmp(p->data, data, size) == 0);
}

static void got_packet(void *context, const PacketHeader *header, const void *data, size_t size)
{
    CHECK(context == b);
    for (int i = 0; i < WANTED_MAX; i++)
        if (b->wanted[i].header.type && same_packet(&b->wanted[i], header, data, size)) {
            note((char)('a' + i));
            return;
        }
    note('?');
}

static void got_text(void *context, const char *text, size_t size)
{
    CHECK(context == b && size > 0);
    if (size > sizeof b->text - b->text_size)
        size = sizeof b->text - b->text_size;
    memcpy(b->text + b->text_size, text, size);
    b->text_size += size;
    note('-');
}

static const PacketReaderUser saver = { got_packet, got_text, .saves_text = true };
static const PacketReaderUser dropper = { got_packet, got_text, .saves_text = false };

/* A new reader, which has seen nothing. What is on the line and what is wanted stay. */
static void restart(const PacketReaderUser *user)
{
    packet_reader_init(&b->reader, user, b);
    memset(b->order, 0, sizeof b->order);
    b->order_size = b->text_size = 0;
}

static bool got(const char *order, const char *text)
{
    if (strcmp(b->order, order) == 0 && b->text_size == strlen(text) &&
        memcmp(b->text, text, b->text_size) == 0)
        return true;
    test_print("found: ");
    test_print(b->order);
    test_print("\n");
    return false;
}

static void put(const void *bytes, size_t size)
{
    memcpy(b->line + b->line_size, bytes, size);
    b->line_size += size;
}

static void put_text(const char *text)
{
    put(text, strlen(text));
}

static void put_packet(const Packet *p)
{
    b->line_size += packet_build(&p->header, p->data, p->size, b->line + b->line_size);
}

static void read_line(size_t at_once)
{
    for (size_t i = 0; i < b->line_size; i += at_once) {
        size_t left = b->line_size - i;
        packet_reader_add(&b->reader, b->line + i, left < at_once ? left : at_once, 0);
    }
}

/* The same however the bytes come. */
static bool line_gives(const char *order, const char *text, unsigned damaged)
{
    static const size_t at_once[] = { SIZE_MAX / 2, 1, 7 };

    for (size_t i = 0; i < sizeof at_once / sizeof at_once[0]; i++) {
        restart(&saver);
        read_line(at_once[i]);
        if (!got(order, text) || b->reader.damaged != damaged)
            return false;
    }
    return true;
}

static void want(int i, uint8_t type, uint32_t number, uint32_t confirmed, const void *data,
                 size_t size)
{
    b->wanted[i] = (Packet){ { type, 0x12345678, number, confirmed }, data, size };
}

static void clear(void)
{
    memset(b->wanted, 0, sizeof b->wanted);
    b->line_size = 0;
}

/* ---- Tests ---- */

static void test_crc(void)
{
    CHECK(crc32(0, "123456789", 9) == 0xcbf43926);
    CHECK(crc32(crc32(0, "1234", 4), "56789", 5) == 0xcbf43926);
}

/* Those of doc/internals/pc-link.md, which another program made. */
static void test_known(void)
{
    static const uint8_t version[] = { 2, 0, 0, 0 };
    static const struct {
        uint8_t type;
        uint32_t confirmed;
        const void *data;
        size_t size;
        uint8_t bytes[25];
        size_t bytes_size;
    } known[] = {
        { 1, 0, version, 4, { 0x00, 0x06, 0x01, 0x78, 0x56, 0x34, 0x12, 0x01, 0x01, 0x01, 0x01, 0x01,
                          0x01, 0x01, 0x02, 0x02, 0x01, 0x01, 0x05, 0xdd, 0x36, 0x77, 0x82, 0x00 },
          24 },
        { 2, 0, version, 4, { 0x00, 0x06, 0x02, 0x78, 0x56, 0x34, 0x12, 0x01, 0x01, 0x01, 0x01, 0x01,
                          0x01, 0x01, 0x02, 0x02, 0x01, 0x01, 0x05, 0x59, 0x6d, 0xed, 0xd1, 0x00 },
          24 },
        { 4, 0, "hi", 3, { 0x00, 0x06, 0x04, 0x78, 0x56, 0x34, 0x12, 0x01, 0x01, 0x01, 0x01, 0x01,
                           0x01, 0x01, 0x03, 0x68, 0x69, 0x05, 0x7e, 0x2f, 0x8e, 0xfb, 0x00 },
          23 },
        { 5, 1, NULL, 0, { 0x00, 0x06, 0x05, 0x78, 0x56, 0x34, 0x12, 0x01, 0x01, 0x01, 0x02, 0x01,
                           0x01, 0x01, 0x05, 0x2c, 0x3a, 0x84, 0xfb, 0x00 },
          20 },
    };

    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        clear();
        want(0, known[i].type, 0, known[i].confirmed, known[i].data, known[i].size);
        put_packet(&b->wanted[0]);
        CHECK(b->line_size == known[i].bytes_size);
        CHECK(memcmp(b->line, known[i].bytes, known[i].bytes_size) == 0);

        b->line_size = 0;
        put(known[i].bytes, known[i].bytes_size);
        CHECK(line_gives("a", "", 0));
    }
}

typedef enum { ALL_ZEROS, NO_ZEROS, MIXED, FILLS } Fill;

static void fill(Fill how, size_t size)
{
    for (size_t i = 0; i < size; i++)
        b->data[i] = how == ALL_ZEROS  ? 0
                     : how == NO_ZEROS ? (uint8_t)(i % 255 + 1)
                                       : (uint8_t)(i * 7 % 11 % 4);
}

static void test_sizes(void)
{
    static const size_t sizes[] = { 0, 1, 239, 240, 241, 242, 243, 253, 254, 255, 508, 509,
                                    PACKET_DATA_MAX };

    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++)
        for (Fill how = 0; how < FILLS; how++) {
            clear();
            fill(how, sizes[i]);
            /* No zeros in the header either, or the longest groups wouldn't come. */
            b->wanted[0] = (Packet){ { 7, 0x11111111, 0x22222222, 0x33333333 }, b->data, sizes[i] };
            put_packet(&b->wanted[0]);
            CHECK(b->line_size <= PACKET_SIZE_MAX);
            CHECK(b->line[0] == 0 && b->line[b->line_size - 1] == 0);
            CHECK(!memchr(b->line + 1, 0, b->line_size - 2));
            CHECK(line_gives("a", "", 0));
        }

    CHECK(packet_build(&b->wanted[0].header, b->data, PACKET_DATA_MAX + 1, b->line) == 0);
}

/* Contents of any bytes and size, with a good CRC-32 if they have room for one. In COBS without
 * groups of 254, so with less than that between two zeros. */
static void put_contents(uint8_t *contents, size_t size)
{
    size_t group;

    if (size >= 4) {
        uint32_t crc = crc32(0, contents, size - 4);
        for (int i = 0; i < 4; i++)
            contents[size - 4 + i] = (uint8_t)(crc >> 8 * i);
    }
    b->line[b->line_size++] = 0;
    group = b->line_size++;
    for (size_t i = 0; i < size; i++) {
        if (contents[i]) {
            b->line[b->line_size++] = contents[i];
            continue;
        }
        b->line[group] = (uint8_t)(b->line_size - group);
        group = b->line_size++;
    }
    b->line[group] = (uint8_t)(b->line_size - group);
    b->line[b->line_size++] = 0;
}

static void test_final_group(void)
{
    /* With the header and the CRC-32, the contents are one whole group of 254. */
    clear();
    fill(NO_ZEROS, 254 - HEADER_AND_CRC);
    b->wanted[0] = (Packet){ { 7, 0x11111111, 0x22222222, 0x33333333 }, b->data,
                             254 - HEADER_AND_CRC };
    put_packet(&b->wanted[0]);
    CHECK(b->line_size == 257 && b->line[1] == 0xff);
    CHECK(line_gives("a", "", 0));

    b->line[256] = 1;
    b->line[b->line_size++] = 0;
    CHECK(line_gives("a", "", 0));
}

static void test_order(void)
{
    clear();
    want(0, 4, 0, 0, "first", 5);
    want(1, 4, 1, 9, "\0second\0", 8);
    want(2, 5, 0, 7, NULL, 0);
    put_text("before\n");
    put_packet(&b->wanted[0]);
    put_text("\033[31mr\303\251d\tnow\r\n");
    put_packet(&b->wanted[1]);
    put_packet(&b->wanted[2]);
    put_text("after\n");
    CHECK(line_gives("-a-bc-", "before\n\033[31mr\303\251d\tnow\r\nafter\n", 0));
}

/* Packet a, of 40 bytes, text, and packet b, which must arrive whatever happens to a. */
static size_t put_two(void)
{
    size_t size;

    clear();
    fill(MIXED, 20);
    want(0, 4, 3, 2, b->data, 20);
    want(1, 4, 4, 2, "good", 4);
    put_packet(&b->wanted[0]);
    size = b->line_size;
    put_text("text");
    put_packet(&b->wanted[1]);
    return size;
}

static bool second_arrives(void)
{
    restart(&saver);
    read_line(SIZE_MAX / 2);
    return !strchr(b->order, '?') && b->order_size > 0 && b->order[b->order_size - 1] == 'b';
}

static void test_damage(void)
{
    size_t size = put_two();
    unsigned failed = 0;

    CHECK(size == 40);
    CHECK(second_arrives() && got("a-b", "text"));

    for (size_t i = 0; i < size; i++)
        for (int bit = 0; bit < 8; bit++) {
            put_two();
            b->line[i] ^= (uint8_t)(1 << bit);
            failed += !second_arrives();
        }
    CHECK(failed == 0);

    for (size_t i = 0; i < size; i++) {
        put_two();
        b->line_size--;
        memmove(b->line + i, b->line + i + 1, b->line_size - i);
        failed += !second_arrives();
    }
    CHECK(failed == 0);

    for (size_t i = 0; i <= size; i++)
        for (int byte = 0; byte < 256; byte++) {
            put_two();
            memmove(b->line + i + 1, b->line + i, b->line_size - i);
            b->line[i] = (uint8_t)byte;
            b->line_size++;
            failed += !second_arrives();
        }
    CHECK(failed == 0);
}

static void test_lost_zeros(void)
{
    /* The first: the packet looks like text. What was text before and after it is all there. */
    clear();
    want(0, 5, 0, 0, NULL, 0);
    put_text("before");
    put_packet(&b->wanted[0]);
    memmove(b->line + 6, b->line + 7, b->line_size - 7);
    b->line_size--;
    put_text("after");
    restart(&saver);
    read_line(1);
    packet_reader_quiet(&b->reader, 100 * MS);
    CHECK(b->text_size > 11 && memcmp(b->text, "before", 6) == 0);
    CHECK(memcmp(b->text + b->text_size - 5, "after", 5) == 0);
    CHECK(b->reader.damaged == 0);

    /* The last: the text after it comes when the silence says that there is no more. */
    clear();
    put_text("before");
    put_packet(&b->wanted[0]);
    b->line_size--;
    put_text("\nafter");
    restart(&saver);
    read_line(1);
    CHECK(got("-", "before"));
    packet_reader_quiet(&b->reader, 100 * MS);
    CHECK(b->text_size >= 12 && memcmp(b->text + b->text_size - 6, "\nafter", 6) == 0);
    CHECK(b->reader.damaged == 1);

    /* The last, with another packet right behind it: the first zero of that one ends the first
     * packet, so that one is taken for text, and the third arrives. */
    clear();
    want(0, 4, 0, 0, "a", 1);
    want(1, 4, 1, 0, "b", 1);
    want(2, 4, 2, 0, "c", 1);
    put_packet(&b->wanted[0]);
    b->line_size--;
    put_packet(&b->wanted[1]);
    put_packet(&b->wanted[2]);
    restart(&saver);
    read_line(1);
    CHECK(strcmp(b->order, "a-c") == 0);
}

static const char report[] = "CRASH: memory fault at 0x8\n  write_to_8 at test.c:12\n";

/* The first bytes of a packet that a crash cut, up to one that text can't have. */
static void put_half(void)
{
    static const uint8_t half[] = { 0x00, 0x06, 0x04, 0x78, 0x56, 0x34, 0x12, 0x01 };

    put(half, sizeof half);
}

static void test_half(void)
{
    clear();
    put_half();
    put_text(report);

    restart(&saver);
    read_line(1);
    packet_reader_quiet(&b->reader, 99 * MS);
    CHECK(got("", ""));
    packet_reader_quiet(&b->reader, 100 * MS);
    CHECK(got("-", report) && b->reader.damaged == 1);

    restart(&dropper);
    read_line(1);
    packet_reader_quiet(&b->reader, 100 * MS);
    CHECK(got("", "") && b->reader.damaged == 1);
    packet_reader_add(&b->reader, "keys", 4, 101 * MS);
    CHECK(got("-", "keys"));
}

static void test_long_report(void)
{
    char *all = mem_alloc(sizeof b->text);
    size_t size = 0;

    CHECK(all != NULL);
    if (!all)
        return;
    while (size < PACKET_SIZE_MAX + 500)
        size += (size_t)snprintf(all + size, 32, "line at %u\n", (unsigned)size);

    clear();
    put_half();
    put_text(all);
    CHECK(line_gives("-", all, 1)); /* without packet_reader_quiet */
    mem_free(all);
}

/* Two packets of the largest size, which a loss joined: the zeros between them are gone. The rest of
 * the second has bytes 1c, Ctrl-\. The third is whole. */
static void put_joined(void)
{
    clear();
    fill(NO_ZEROS, PACKET_DATA_MAX);
    want(0, 7, 0, 0, b->data, PACKET_DATA_MAX);
    want(1, 7, 1, 0, b->data, PACKET_DATA_MAX);
    want(2, 4, 2, 0, "whole", 5);
    put_packet(&b->wanted[0]);
    b->line_size -= 1;
    size_t second = b->line_size;
    put_packet(&b->wanted[1]);
    b->line_size--;
    memmove(b->line + second, b->line + second + 1, b->line_size - second);
}

static void test_joined(void)
{
    static const size_t at_once[] = { SIZE_MAX / 2, 1, 7 };

    put_joined();
    CHECK(b->line_size > PACKET_SIZE_MAX);
    CHECK(memchr(b->line + PACKET_SIZE_MAX, 0x1c, b->line_size - PACKET_SIZE_MAX) != NULL);
    for (size_t i = 0; i < sizeof at_once / sizeof at_once[0]; i++) {
        put_joined();
        put_packet(&b->wanted[2]);
        restart(&dropper);
        read_line(at_once[i]);
        CHECK(got("c", "") && b->reader.damaged == 1);
        packet_reader_add(&b->reader, "keys", 4, 0);
        CHECK(got("c-", "keys"));

        /* The PC's side hands the rest over. */
        restart(&saver);
        read_line(at_once[i]);
        CHECK(strcmp(b->order, "-c") == 0 && memchr(b->text, 0x1c, b->text_size) != NULL);
    }

    /* The zero that ends the second is lost too: silence ends the dropping. */
    put_joined();
    b->line_size--;
    restart(&dropper);
    read_line(1);
    packet_reader_add(&b->reader, "\x1c", 1, 0);
    packet_reader_quiet(&b->reader, 99 * MS);
    packet_reader_add(&b->reader, "\x1c", 1, 99 * MS);
    CHECK(got("", ""));
    packet_reader_quiet(&b->reader, 199 * MS);
    packet_reader_add(&b->reader, "\x1c", 1, 200 * MS);
    CHECK(got("-", "\x1c") && b->reader.damaged == 1);

    /* A piece that was given up for silence drops nothing of what comes after it. */
    clear();
    put_half();
    restart(&dropper);
    read_line(1);
    packet_reader_quiet(&b->reader, 100 * MS);
    packet_reader_add(&b->reader, "\x1c", 1, 101 * MS);
    CHECK(got("-", "\x1c"));
}

static void test_quiet(void)
{
    /* A pause that nobody saw as silence. */
    clear();
    want(0, 4, 0, 0, "late", 4);
    put_packet(&b->wanted[0]);
    restart(&saver);
    packet_reader_add(&b->reader, b->line, 10, 0);
    packet_reader_add(&b->reader, b->line + 10, b->line_size - 10, 200 * MS);
    CHECK(got("a", ""));

    /* A zero from nowhere. */
    restart(&dropper);
    packet_reader_add(&b->reader, "", 1, 0);
    packet_reader_quiet(&b->reader, 100 * MS);
    packet_reader_add(&b->reader, "text", 4, 101 * MS);
    CHECK(got("-", "text") && b->reader.damaged == 0);

    /* The same, with the text at once: it only waits. */
    restart(&dropper);
    packet_reader_add(&b->reader, "\0text", 5, 0);
    CHECK(got("", ""));
    packet_reader_quiet(&b->reader, 100 * MS);
    CHECK(got("-", "text") && b->reader.damaged == 0);
}

static void test_wrong(void)
{
    static const uint8_t past_end[] = { 0x00, 0x05, 0x01, 0x02, 0x00 };
    static const uint8_t far_past_end[] = { 0x00, 0xff, 0x01, 0x00 };
    uint8_t contents[HEADER_AND_CRC];

    clear();
    put(past_end, sizeof past_end);
    CHECK(line_gives("", "", 1));
    clear();
    put(far_past_end, sizeof far_past_end);
    CHECK(line_gives("", "", 1));

    /* Too short, with a good CRC-32 from 4 bytes on. */
    for (size_t size = 0; size < HEADER_AND_CRC; size++) {
        memset(contents, 1, sizeof contents);
        clear();
        put_contents(contents, size);
        CHECK(line_gives("", "", 1));
    }
    memset(contents, 1, sizeof contents);
    clear();
    b->wanted[0] = (Packet){ { 1, 0x01010101, 0x01010101, 0x01010101 }, NULL, 0 };
    put_contents(contents, HEADER_AND_CRC);
    CHECK(line_gives("a", "", 0));

    /* One byte more than a packet can carry. With all these zeros it isn't too long on the line. */
    uint8_t *large = mem_alloc(PACKET_DATA_MAX + 1 + HEADER_AND_CRC);
    CHECK(large != NULL);
    if (!large)
        return;
    memset(large, 0, PACKET_DATA_MAX + 1 + HEADER_AND_CRC);
    large[0] = 1;
    clear();
    put_contents(large, PACKET_DATA_MAX + 1 + HEADER_AND_CRC);
    CHECK(b->line_size <= PACKET_SIZE_MAX);
    CHECK(line_gives("", "", 1));
    mem_free(large);
}

void kernel_main(void)
{
    b = mem_alloc(sizeof *b);
    CHECK(b != NULL);
    if (b) {
        memset(b, 0, sizeof *b);
        test_crc();
        test_known();
        test_sizes();
        test_final_group();
        test_order();
        test_damage();
        test_lost_zeros();
        test_half();
        test_long_report();
        test_joined();
        test_quiet();
        test_wrong();
        mem_free(b);
    }
    test_end();
}
