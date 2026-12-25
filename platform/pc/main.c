#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "pc.h"
#include "platform.h"

static void print_usage(FILE *file)
{
    fprintf(file,
            "Usage: emulator [--dir PATH]\n"
            "Runs Two of Hearts on this PC. Ctrl-C stops it.\n"
            "  --dir PATH  the emulator's folder (~/.two-of-hearts)\n"
            "  --help      shows this text\n");
}

/* Returns the folder, or NULL for the default one. */
static const char *read_options(int argc, char **argv)
{
    static const struct option options[] = {
        { "dir", required_argument, NULL, 'd' },
        { "help", no_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    const char *folder = NULL;
    int option;

    while ((option = getopt_long(argc, argv, "", options, NULL)) != -1) {
        switch (option) {
        case 'd':
            folder = optarg;
            break;
        case 'h':
            print_usage(stdout);
            exit(0);
        default: /* getopt_long has said what is wrong */
            print_usage(stderr);
            exit(2);
        }
    }
    if (optind < argc) {
        fprintf(stderr, "unexpected argument: %s\n", argv[optind]);
        print_usage(stderr);
        exit(2);
    }
    return folder;
}

static void run_kernel(void *arg)
{
    (void)arg;
    kernel_main();
}

static void stop_and_exit(void *arg)
{
    (void)arg;
    kernel_stop();
    exit(0);
}

int main(int argc, char **argv)
{
    sigset_t stop_signals;
    int signal_number;

    system_init(argv);
    folder_open(read_options(argc, argv));

    /* Before any thread exists, so that all inherit it and only sigwait gets these. */
    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGINT);
    sigaddset(&stop_signals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &stop_signals, NULL);

    fault_init();
    log_init();
    drivers_init();
    log_info("platform", "PC, %d MB, folder %s", MEMORY_MB, folder_path());

    if (!thread_create("kernel", run_kernel, NULL, 0, PRIORITY_NORMAL))
        kernel_crash("cannot create the kernel's thread");

    sigwait(&stop_signals, &signal_number);

    /* From here on, a second Ctrl-C ends the program at once. */
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    pthread_sigmask(SIG_UNBLOCK, &stop_signals, NULL);

    /* Not here: stopping waits, and only the kernel's threads can. */
    if (!thread_create("stop", stop_and_exit, NULL, 0, PRIORITY_NORMAL))
        kernel_crash("cannot create the thread that stops the kernel");
    for (;;)
        pause();
}
