#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "driver.h"
#include "first-program.h"
#include "fs.h"
#include "kernel.h"
#include "log.h"
#include "net/net-clock.h"
#include "pc.h"
#include "platform.h"

static void print_usage(FILE *file)
{
    fprintf(file,
            "Usage: emulator [--dir PATH] [--card PATH | --no-card] [--rom FILE]\n"
            "                [--sound-file FILE] [--window] [--program FILE] [--port-offset N]\n"
            "                [--no-framebuffer] [--no-net-clock] [--no-keyboard]\n"
            "                [--no-init]\n"
            "Runs Two of Hearts on this PC. Ctrl-C stops it, and Ctrl-\\ opens kshell.\n"
            "  --dir PATH         the emulator's folder (~/.two-of-hearts)\n"
            "  --card PATH        the SD card, a folder or an image file (sd, in the emulator's folder)\n"
            "  --no-card          starts without an SD card\n"
            "  --rom FILE         the image with the files of /rom (rom.img, beside this program)\n"
            "  --sound-file FILE  also writes the sound to this WAV file\n"
            "  --window           opens a window, with keyboard, mouse and sound\n"
            "  --program FILE     runs this program after the start\n"
            "  --port-offset N    added to the ports 1 to 1023 (8000); 0 or 1023 to 64512\n"
            "  --no-framebuffer   a screen whose framebuffer the CPU can't reach\n"
            "  --no-net-clock     doesn't ask the internet for the time, whatever the settings say\n"
            "  --no-keyboard      without the PC's keyboard: the kernel then searches for a Bluetooth one\n"
            "  --no-init          doesn't start /rom/bin/init\n"
            "  --help             shows this text\n");
}

typedef struct {
    const char *folder; /* NULL for the default one */
    const char *card;   /* a folder or an image file, or NULL for the default folder */
    bool no_card;
    const char *rom;    /* the image of /rom, or NULL for the usual one */
    const char *sound_file; /* or NULL */
    const char *program;    /* its file, or NULL */
    unsigned port_offset;
    bool window;
    bool no_framebuffer;
    bool no_net_clock;
    bool no_keyboard;
    bool no_init;
} Options;

/* Ends the program if it is not a number that keeps every low port a high and valid one. */
static unsigned read_port_offset(const char *text)
{
    char *end;
    unsigned long value = strtoul(text, &end, 10);

    if (text[0] >= '0' && text[0] <= '9' && *end == '\0' &&
        (value == 0 || (value >= 1023 && value <= 64512)))
        return (unsigned)value;
    fprintf(stderr, "not a port offset: %s\n", text);
    print_usage(stderr);
    exit(2);
}

static Options read_options(int argc, char **argv)
{
    static const struct option options[] = {
        { "dir", required_argument, NULL, 'd' },
        { "card", required_argument, NULL, 'c' },
        { "no-card", no_argument, NULL, 'n' },
        { "rom", required_argument, NULL, 'r' },
        { "sound-file", required_argument, NULL, 's' },
        { "program", required_argument, NULL, 'p' },
        { "port-offset", required_argument, NULL, 'o' },
        { "window", no_argument, NULL, 'w' },
        { "no-framebuffer", no_argument, NULL, 'f' },
        { "no-net-clock", no_argument, NULL, 't' },
        { "no-keyboard", no_argument, NULL, 'k' },
        { "no-init", no_argument, NULL, 'i' },
        { "help", no_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    Options chosen = { .port_offset = 8000 };
    int option;

    while ((option = getopt_long(argc, argv, "", options, NULL)) != -1) {
        switch (option) {
        case 'd':
            chosen.folder = optarg;
            break;
        case 'c':
            chosen.card = optarg;
            break;
        case 'n':
            chosen.no_card = true;
            break;
        case 'r':
            chosen.rom = optarg;
            break;
        case 's':
            chosen.sound_file = optarg;
            break;
        case 'p':
            chosen.program = optarg;
            break;
        case 'o':
            chosen.port_offset = read_port_offset(optarg);
            break;
        case 'w':
            chosen.window = true;
            break;
        case 'f':
            chosen.no_framebuffer = true;
            break;
        case 't':
            chosen.no_net_clock = true;
            break;
        case 'k':
            chosen.no_keyboard = true;
            break;
        case 'i':
            chosen.no_init = true;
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
    if (chosen.card && chosen.no_card) {
        fprintf(stderr, "--card and --no-card exclude each other\n");
        print_usage(stderr);
        exit(2);
    }
    return chosen;
}

static _Noreturn void refuse_card(const char *path, const char *reason)
{
    fprintf(stderr, "cannot use %s as the SD card: %s\n", path, reason);
    exit(1);
}

static void put_in_folder(const char *path)
{
    const char *reason;
    FileTree *tree = card_folder_open(path, &reason);

    if (!tree)
        refuse_card(path, reason);
    disk_init(NULL);
    fs_add_tree(tree);
    log_info("sd", "the card is the folder %s", path);
}

static void put_in_card(const Options *chosen)
{
    char path[PATH_MAX];
    struct stat s;

    if (chosen->no_card) {
        disk_init(NULL);
    } else if (!chosen->card) {
        snprintf(path, sizeof path, "%s/sd", folder_path());
        if (mkdir(path, 0700) < 0 && errno != EEXIST)
            refuse_card(path, strerror(errno));
        put_in_folder(path);
    } else if (stat(chosen->card, &s) == 0 && S_ISDIR(s.st_mode)) {
        put_in_folder(chosen->card);
    } else {
        disk_init(chosen->card);
    }
}

static void run_kernel(void *arg)
{
    const char *program = arg;

    kernel_main();
    if (program)
        start_program_file(program);
}

static void stop_and_exit(void *arg)
{
    (void)arg;
    if (platform_start_is_empty() && !kernel_is_whole())
        log_drain(); /* what kernel_stop needs may never have started */
    else
        kernel_stop();
    exit(0);
}

int main(int argc, char **argv)
{
    sigset_t stop_signals, signals;
    int signal_number;

    system_init(argv);

    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGINT);
    sigaddset(&stop_signals, SIGTERM);
    signals = stop_signals;
    sigaddset(&signals, SIGUSR1); /* asks for a screenshot */
    sigaddset(&signals, SIGQUIT); /* Ctrl-\: asks for kshell */
    /* Before any thread exists, so that all inherit it and only sigwait gets these. */
    pthread_sigmask(SIG_BLOCK, &signals, NULL);

    /* Then the lock file has our number, and another process may signal it. */
    Options chosen = read_options(argc, argv);
    folder_open(chosen.folder);
    link_open();
    if (chosen.window)
        window_open(&signals);

    fault_init();
    code_init();
    log_init();
    drivers_init();
    graphics_init();
    graphics_hide_framebuffer(chosen.no_framebuffer);
    input_init();
    if (chosen.no_keyboard)
        input_leave_out_keyboard();
    rtc_init();
    nvram_init();
    log_info("platform", "PC, %d MB, folder %s", MEMORY_MB, folder_path());
    put_in_card(&chosen);
    rom_image_open(chosen.rom);
    network_init(chosen.port_offset);
    if (chosen.no_net_clock)
        net_clock_turn_off();
    if (chosen.no_init)
        first_program_leave_out();
    wifi_init();
    bt_init();
    sound_init(chosen.sound_file);
    if (chosen.window)
        speaker_init();

    if (!thread_create("kernel", run_kernel, (void *)chosen.program, 0, PRIORITY_NORMAL))
        kernel_crash("cannot create the kernel's thread");

    if (chosen.window) {
        window_run();
        window_close();
    } else {
        while (sigwait(&signals, &signal_number) == 0 && !sigismember(&stop_signals, signal_number))
            if (threads_frozen()) /* these two take locks */
                continue;
            else if (signal_number == SIGQUIT)
                kshell_ask();
            else
                screenshot_save();
        if (threads_frozen()) /* kshell is open, after a crash: nothing can be stopped cleanly */
            end_crashed();
    }

    bool by_off = system_ending();
    console_restore();

    /* Not here: stopping waits, and only the kernel's threads can. */
    if (!thread_create("stop", stop_and_exit, NULL, 0, PRIORITY_NORMAL))
        kernel_crash("cannot create the thread that stops the kernel");

    /* From here on, a second Ctrl-C ends the program at once. After an off the first one may still come. */
    if (by_off)
        sigwait(&stop_signals, &signal_number);
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    pthread_sigmask(SIG_UNBLOCK, &stop_signals, NULL);
    for (;;)
        pause();
}
