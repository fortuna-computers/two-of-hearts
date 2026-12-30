/* Kshell's ps, and ram where Linux forbids it. */
#include <sys/mman.h>
#include <unistd.h>

#include "kernel.h"
#include "kshell/output.h"
#include "module.h"
#include "process.h"
#include "resolver.h"

static atomic_int ended;

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    (void)number;
    (void)end;
    (void)arg;
    atomic_fetch_add(&ended, 1);
}

static int start(const char *file_name, const char *name)
{
    size_t size;
    void *file = program_file(file_name, &size);
    int number = 0;

    CHECK(process_start_file(name, file, size, NULL, on_end, NULL, &number) == CODE_OK);
    mem_free(file);
    return number;
}

static void test_ps(void)
{
    PRINTS("ps", "No program is running.\n");
    PRINTS("ps 1", "!1: no program has this number; ps lists them\n");

    CHECK(start("sleep-forever", "sleeper") == 1);
    CHECK(start("call-loop", "a name longer than thirty-one bytes") == 2);
    thread_sleep(100);
    PRINTS("ps", NULL);
    CHECK(printed("number  name                                     time  stack used\n"));
    CHECK(printed("     1  sleeper                          "));
    CHECK(printed("     2  a name longer than thirty-one b  "));
    CHECK(!printed("ending"));

    processes_pause();
    CHECK(start("sleep-forever", "third") == 3);
    thread_sleep(20);
    PRINTS("ps", NULL);
    CHECK(printed("     1  sleeper ") && printed("     3  third "));
    PRINTS("ps 3", NULL);
    CHECK(printed("number      3\nname        third\ntime        "));
    CHECK(printed(" s\nstack used  ") && printed("\nending      no\n"));
    PRINTS("ps 4", "!4: no program has this number; ps lists them\n");
    PRINTS("ps x", "!x: no program has this number; ps lists them\n");
    PRINTS("ps 1 2", "!usage: ps [NUMBER]\n");
    processes_resume();

    ProcessInfo list[2];
    CHECK(processes_list(list, 2) == 3 && list[0].number == 3 && list[1].number == 2);
    CHECK(list[0].thread != list[1].thread && !list[0].ending);
    processes_end();
    CHECK(atomic_load(&ended) == 3);
    PRINTS("ps", "No program is running.\n");

    int number = 0; /* a module of the kernel, which has no thread */
    CHECK(process_add_module("module", &number) == OK && number == 4);
    PRINTS("ps", NULL);
    CHECK(printed("     4  module                                      -  -  kernel\n"));
    PRINTS("ps 4", "number      4\nname        module\ntime        -\nstack used  -\nkernel      yes\n");
    PRINTS("kill 4", "!4: part of the kernel, so it can't be ended\n");
}

/* Two pages, of which only the first can be read. */
static void test_crossing(void)
{
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    char *pages = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    static char command[64], wanted[512];
    unsigned long at = (unsigned long)(pages + page - 16);

    CHECK(pages != MAP_FAILED && mprotect(pages + page, page, PROT_NONE) == 0);
    memset(pages, 'x', page);
    snprintf(command, sizeof command, "ram %lx 48", at);
    snprintf(wanted, sizeof wanted,
             "%012lx  78 78 78 78 78 78 78 78 78 78 78 78 78 78 78 78  xxxxxxxxxxxxxxxx\n"
             "%012lx  can't be read\n%012lx  can't be read\n", at, at + 16, at + 32);
    PRINTS(command, wanted);
    snprintf(command, sizeof command, "wram %lx 1 2", at + 15);
    PRINTS(command, "!it can't be written there\n");
    CHECK(pages[page - 1] == 'x');
}

void kernel_main(void)
{
    CHECK(processes_list(NULL, 0) == 0); /* before modules_init */
    resolver_init();
    modules_init();
    test_ps();
    test_crossing();
    test_end();
}
