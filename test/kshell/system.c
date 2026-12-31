/* The commands on threads and memory. ps, which needs programs, is in test/pc/kshell-system.c. */
#include <inttypes.h>

#include "output.h"

#define MB (1024 * 1024)

static char command[128], wanted[1024];

/* Runs "NAME ADDRESS REST". */
#define PRINTS_AT(name, address, rest, wanted_text) do { \
        snprintf(command, sizeof command, "%s %" PRIxPTR " %s", name, (uintptr_t)(address), rest); \
        PRINTS(command, wanted_text); \
    } while (0)

/* As ram shows an address. */
static const char *shown(uintptr_t address)
{
    static char texts[4][24];
    static unsigned next;
    char *text = texts[next++ % 4];

    snprintf(text, sizeof texts[0], "%0*" PRIxPTR, sizeof address > 4 ? 12 : 8, address);
    return text;
}

static void test_ram(void)
{
    static const char bytes[] = "Two of \x01\x7f\xff" "Hearts%s \x10";
    uintptr_t at = (uintptr_t)bytes;

    snprintf(wanted, sizeof wanted,
             "%s  54 77 6f 20 6f 66 20 01 7f ff 48 65 61 72 74 73  Two of ...Hearts\n"
             "%s  25 73 20 10                                      %%s .\n",
             shown(at), shown(at + 16));
    PRINTS_AT("ram", at, "20", wanted);
    PRINTS_AT("ram", at, "0x14", wanted);
    snprintf(command, sizeof command, "ram 0x%" PRIXPTR " 20", at);
    PRINTS(command, wanted);

    static char many[272];
    PRINTS_AT("ram", many, "", NULL);
    CHECK(printed(shown((uintptr_t)many + 240)) && !printed(shown((uintptr_t)many + 256)));

    PRINTS("ram", "!usage: ram ADDRESS [BYTES]\n");
    PRINTS("ram here", "!here: not an address, which is hexadecimal\n");
    PRINTS("ram -1", "!-1: not an address, which is hexadecimal\n");
    PRINTS("ram 0x", "!0x: not an address, which is hexadecimal\n");
    PRINTS("ram 11112222333344445", "!11112222333344445: not an address, which is hexadecimal\n");
    PRINTS("ram 10 0", "!0: not a number of bytes, from 1 to 65536\n");
    PRINTS("ram 10 65537", "!65537: not a number of bytes, from 1 to 65536\n");
    PRINTS("ram 10 ten", "!ten: not a number of bytes, from 1 to 65536\n");
}

static unsigned count_lines(void)
{
    unsigned lines = 0;

    for (size_t i = 0; i < last_output.size; i++)
        lines += last_output.text[i] == '\n';
    return lines;
}

static void test_forbidden(void)
{
    snprintf(wanted, sizeof wanted, "%s  can't be read\n%s  can't be read\n", shown(0), shown(16));
    PRINTS("ram 0 32", wanted);
    PRINTS("ram 0 65536", NULL);
    CHECK(count_lines() == 4096);

    /* It stops at the last address. */
    snprintf(wanted, sizeof wanted, "%s  can't be read\n", shown(UINTPTR_MAX));
    PRINTS_AT("ram", UINTPTR_MAX, "", wanted);
    snprintf(wanted, sizeof wanted, "%s  can't be read\n%s  can't be read\n",
             shown(UINTPTR_MAX - 16), shown(UINTPTR_MAX));
    PRINTS_AT("ram", UINTPTR_MAX - 16, "64", wanted);
}

static void test_wram(void)
{
    static unsigned char bytes[17] = "0123456789abcdef";
    /* The kernel's own: on the Nano those of a test are in memory like any other. */
    const char *constant = error_text(ERROR_NO_MEMORY);
    char before = constant[0];

    snprintf(wanted, sizeof wanted,
             "%s  31 32 33                                         123\n"
             "%s  41 0a ff                                         A..\n",
             shown((uintptr_t)bytes + 1), shown((uintptr_t)bytes + 1));
    PRINTS_AT("wram", bytes + 1, "41 a 0xFF", wanted);
    CHECK(memcmp(bytes, "0A\n\xff" "456789abcdef", 17) == 0);

    PRINTS_AT("wram", bytes, "1 2 3 4 5 6 7 8 9 a b c d e f 10", NULL);
    CHECK(bytes[0] == 1 && bytes[15] == 16 && bytes[16] == 0);
    PRINTS_AT("wram", bytes, "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0", "!at most 16 bytes at once\n");
    PRINTS_AT("wram", bytes, "0 100", "!100: not a byte, from 0 to ff\n");
    PRINTS_AT("wram", bytes, "0 x", "!x: not a byte, from 0 to ff\n");
    PRINTS_AT("wram", bytes, "", "!usage: wram ADDRESS BYTE...\n");
    CHECK(bytes[0] == 1);
    PRINTS_AT("wram", constant, "0 0", "!it can't be written there\n");
    CHECK(before != 0 && *(const volatile char *)constant == before);
    PRINTS("wram 0 1", "!it can't be written there\n");
}

/* The free memory that heap shows. */
static size_t shown_free(void)
{
    static char text[512];
    const char *line;
    size_t size = 0;

    PRINTS("heap", NULL);
    for (size_t i = 0; i < last_output.size && size < sizeof text - 1; i++)
        if (!is_color_mark(last_output.text[i]))
            text[size++] = last_output.text[i];
    text[size] = '\0';
    line = strstr(text, "\nfree ");
    CHECK(line && strstr(text, "total ") == text && strstr(text, "\nlargest free piece "));
    size = 0;
    if (line)
        sscanf(line, " free %zu bytes", &size);
    return size;
}

static void test_heap(void)
{
    size_t before = shown_free();
    void *p = mem_alloc(MB);
    size_t with = shown_free();

    CHECK(p && before > with && before - with >= MB && before - with < MB + 4096);
    mem_free(p);
}

static atomic_bool enough, over;

static void work(void *arg)
{
    (void)arg;
    uint64_t start = time_now_us();

    while (time_now_us() - start < 50000)
        ;
    while (!atomic_load(&enough))
        thread_sleep(1);
    atomic_store(&over, true);
}

static void test_tasks(void)
{
    CHECK(thread_create("worker", work, NULL, 4096, PRIORITY_LOW) != NULL);
    thread_sleep(200);
    PRINTS("tasks", NULL);
    CHECK(printed("name             priority                time       %  stack used\n"));
    CHECK(printed("\nworker           low     ") || printed("worker           low     "));
    CHECK(printed(" of "));
    CHECK(COLOR_OF("worker") == COLOR_NAME && COLOR_OF("low ") == COLOR_NORMAL);
    CHECK(color_at_line_end("worker ") == COLOR_NORMAL); /* little of its stack is used */
    atomic_store(&enough, true);
    while (!atomic_load(&over))
        thread_sleep(1);
}

void kernel_main(void)
{
    test_ram();
    test_forbidden();
    test_wram();
    test_heap();
    test_tasks();
    test_end();
}
