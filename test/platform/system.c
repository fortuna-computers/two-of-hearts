#include "kernel.h"
#include "test.h"

static void test_time(void)
{
    uint64_t last = time_now_us();
    int back = 0;

    for (int i = 0; i < 100000; i++) {
        uint64_t now = time_now_us();
        if (now < last)
            back++;
        last = now;
    }
    CHECK(back == 0);
}

static void test_random(void)
{
    unsigned char a[32], b[32];

    random_bytes(a, sizeof a);
    random_bytes(b, sizeof b);
    CHECK(memcmp(a, b, sizeof a) != 0);
}

void kernel_main(void)
{
    test_time();
    test_random();
    test_end();
}
