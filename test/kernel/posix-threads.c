/* What is left of the trial of POSIX's threads (8.7), until posix.1 has it too (8.3.3.2): semaphores, cancelling, and
 * cleanups. All is checked by posix-threads.c of test/programs/, with its library in posix-threads.h. */
#include "program-tests.h"

#include "stream.h"

#ifdef ESP_PLATFORM
#define RACES "300"
#else
#define RACES "2000"
#endif

static void put_other(void)
{
    size_t size;
    void *file = program_file("posix-threads-other", &size);
    Stream *stream;

    CHECK(stream_open("/tmp/posix-threads-other.prog", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0) == OK);
    CHECK(stream_write(stream, file, size, NULL, 0) == OK && stream_close(stream) == OK);
    mem_free(file);
}

void kernel_main(void)
{
    static const char *const cases[][2] = { { "e", "" }, { "s", RACES }, { "h", "" }, { "p", "" }, { "c", "" } };

    program_tests_init("posix-threads");
    put_other();
    create_shared("count", "block", "size", NULL, sizeof(int));

    const size_t before = settled_memory();

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        check_works(cases[i][0], cases[i][1], "");
    check_memory(before);
    test_end();
}
