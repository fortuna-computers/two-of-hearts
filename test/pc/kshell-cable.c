/* What kshell takes for keys among the bytes of the cable: not the packets of the PC link. The
 * test types into its own standard input. */
#include <fcntl.h>
#include <unistd.h>

#include "internal.h"
#include "kernel.h"
#include "pc-link/packet.h"
#include "test.h"

static int cable; /* the PC's end */
static uint8_t packet[PACKET_SIZE_MAX];
static size_t packet_size;

static void write_bytes(const void *bytes, size_t size)
{
    CHECK(write(cable, bytes, size) == (ssize_t)size);
}

static void type(const char *text)
{
    write_bytes(text, strlen(text));
}

/* These keys, all ASCII, must come next. */
static void check_keys(const char *wanted, int line)
{
    for (; *wanted; wanted++) {
        KshellKey key = 0;
        bool came = false;

        WAIT_SOON(came = cable_read_key(&key));
        test_check(came && key == (KshellKey)*wanted, __FILE__, line, "the right key");
    }
}
#define KEYS(wanted) check_keys(wanted, __LINE__)

/* For longer than half a packet is waited for. */
static void check_no_keys(int line)
{
    uint64_t start = time_now_us();
    KshellKey key;

    while (time_now_us() - start < 2 * PACKET_QUIET_US) {
        test_check(!cable_read_key(&key), __FILE__, line, "no key");
        thread_sleep(1);
    }
}
#define NO_KEYS() check_no_keys(__LINE__)

static void test_packets(void)
{
    KshellKey key;

    cable_open();
    CHECK(cable_columns() == 0 && cable_rows() == 0);
    type("ab");
    write_bytes(packet, packet_size);
    type("cd");
    KEYS("abcd");
    NO_KEYS();

    type("e");
    write_bytes(packet, packet_size / 2);
    KEYS("e");
    CHECK(!cable_read_key(&key));
    write_bytes(packet + packet_size / 2, packet_size - packet_size / 2);
    type("f");
    KEYS("f");
    for (int i = 0; i < 3; i++)
        write_bytes(packet, packet_size);
    NO_KEYS();
}

/* The PC link had read the first half. */
static void test_half_packet_before(void)
{
    write_bytes(packet + packet_size / 2, packet_size - packet_size / 2);
    cable_open();
    NO_KEYS();
    type("g");
    KEYS("g");
}

static void test_stray_zero(void)
{
    uint64_t start = time_now_us();

    write_bytes("\0hi", 3);
    KEYS("h");
    CHECK(time_now_us() - start >= PACKET_QUIET_US);
    KEYS("i");
}

static void test_size(void)
{
    KshellKey key = 0;

    type("j\033[30;90Rk");
    cable_open();
    CHECK(cable_columns() == 90 && cable_rows() == 30);
    KEYS("jk");
    type("\001");
    WAIT_SOON(cable_read_key(&key));
    CHECK(key == KEY_SCRIPT);
}

void kernel_main(void)
{
    const PacketHeader hello = { .type = 1, .connection = 0x0d040a63 }; /* with odd keys in it */
    int ends[2];

    CHECK(pipe2(ends, O_CLOEXEC) == 0);
    dup2(ends[0], STDIN_FILENO);
    cable = ends[1];
    packet_size = packet_build(&hello, "\r\004c\r", 4, packet);
    CHECK(packet_size > 0);

    test_packets();
    test_half_packet_before();
    test_stray_zero();
    test_size();
    test_print("\n"); /* after the codes of cable_open */
    test_end();
}
