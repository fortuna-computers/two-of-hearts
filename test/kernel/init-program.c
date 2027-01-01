/* The program /rom/bin/init without a screen and without a card: what it says is only in the log. The rest of what it
 * does: test/user/init.py and test/pc/init.py. */
#include "program-tests.h"

#include "process/process_internal.h"

/* The number of the program with this name; 0: there is none. */
static int find(const char *name)
{
    ProcessInfo list[16];
    size_t count = processes_list(list, 16);

    for (size_t i = 0; i < count && i < 16; i++)
        if (strcmp(list[i].name, name) == 0)
            return list[i].number;
    return 0;
}

void kernel_main(void)
{
    const char *args[] = { "init", NULL };
    const ProcessDescription description = { .path = "/rom/bin/init", .args = args };
    Started init = { 0 };

    log_text = mem_alloc(LOG_SIZE + 1);
    CHECK(log_text != NULL);
    resolver_init();
    modules_init();
    process_folder_init();
    processes_start_thread();

    CHECK(process_start_from_kernel(&description, on_end, &init, &init.number) == OK);
    WAIT_SOON(find("shell") || atomic_load(&init.ended));
    int first = find("terminal");
    CHECK(first != 0 && find("shell") != 0);

    CHECK(process_end(first) == OK);
    WAIT_SOON(logged_times("init: terminal was stopped\n") == 1);
    WAIT_SOON((find("terminal") > first && find("shell")) || atomic_load(&init.ended));
    CHECK(find("terminal") > first);
    CHECK(logged_times("the screen: ") == 0);

    CHECK(process_tell(init.number, "stop") == OK);
    wait_end(&init);
    CHECK(init.end.reason == PROCESS_FINISHED && init.end.result == 0);
    WAIT_SOON(processes_list(NULL, 0) == 0);
    CHECK(processes_list(NULL, 0) == 0);
    test_end();
}
