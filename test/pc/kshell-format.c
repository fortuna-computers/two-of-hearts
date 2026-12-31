/* Kshell's format, on images. Each scenario is a user with an image and a computer of its own, which is
 * this program again, and which the user reaches through the link. All of them run at once. */
#include <sys/stat.h>

#include "driver.h"
#include "format-card.h"
#include "fs.h"
#include "image.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "pc.h"
#include "resolver.h"
#include "script-user.h"
#include "stream.h"

#define MB_SECTORS UINT64_C(2048)
#define GB_SECTORS (1024 * MB_SECTORS)

/* ---- The computer. Its part "test" does what the user can't ---- */

static Error (*write_card)(uint64_t sector, uint32_t count, const void *from);
static unsigned lose_at, fault_at; /* the crash write at which it comes, from 1; 0: never */

static Error write_with_trouble(uint64_t sector, uint32_t count, const void *from)
{
    static unsigned writes;
    char away[128];

    writes++;
    if (writes == lose_at) {
        snprintf(away, sizeof away, "%s.away", getenv("TEST_IMAGE"));
        rename(getenv("TEST_IMAGE"), away);
    }
    if (writes == fault_at)
        kernel_crash("in write %u", writes);
    return write_card(sector, count, from);
}

static Error lose(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)answer, (void)size;
    lose_at = (unsigned)atoi(arguments[0].text);
    return OK;
}

static Error fault(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)answer, (void)size;
    fault_at = (unsigned)atoi(arguments[0].text);
    return OK;
}

static atomic_bool busy;

static void hold_card(void *arg)
{
    (void)arg;
    lock(disk_driver.common.part.lock);
    atomic_store(&busy, true);
    for (;;)
        thread_sleep(FOREVER);
}

static Error crash_with_lock(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)arguments, (void)answer, (void)size;
    CHECK(thread_create("holder", hold_card, NULL, 4096, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&busy));
    kernel_crash("reason 42");
}

/* Not a program, which kshell would pause. */
static void write_file(void *arg)
{
    static const char text[5000];
    Stream *stream = NULL;

    (void)arg;
    CHECK(stream_open("/sd/file", OPEN_WRITE | OPEN_CREATE, &stream, 0) == OK);
    for (;;) {
        CHECK(stream_write(stream, text, sizeof text, NULL, 0) == OK);
        atomic_store(&busy, true);
    }
}

static Error start_writing(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)arguments, (void)answer, (void)size;
    CHECK(thread_create("writer", write_file, NULL, 16384, PRIORITY_LOW));
    WAIT_SOON(atomic_load(&busy));
    return OK;
}

static const Value number_arguments[] = { { "NUMBER", .type = VALUE_TEXT }, { 0 } };
static const Action actions[] = {
    { "lose", .arguments = number_arguments, .run = lose },
    { "fault", .arguments = number_arguments, .run = fault },
    { "crash", .run = crash_with_lock },
    { "write", .run = start_writing },
    { 0 },
};
static Part part = { .name = "test", .actions = actions };

static void run_computer(void)
{
    write_card = disk_driver.crash_disk_write;
    disk_driver.crash_disk_write = write_with_trouble;
    resolver_init();
    modules_init();
    part_register(&part);
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
    log_info("test", "the computer is ready");
}

/* ---- What a user does ---- */

static char image_path[100];
static struct stat image_before, link_before;

static void make_file(const char *path, uint64_t sectors)
{
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);

    CHECK(fd >= 0 && ftruncate(fd, (off_t)(sectors * SECTOR_SIZE)) == 0);
    close(fd);
}

/* The image isn't made: it may be a folder, or nothing. */
static void start_with(const char *path)
{
    static char option[120];
    char link[600];

    snprintf(option, sizeof option, "--card=%s", path);
    setenv("TEST_IMAGE", path, 1);
    computer_option = option;
    start_with_link();
    snprintf(link, sizeof link, "%s/computer0/.two-of-hearts/link", getenv("HOME"));
    CHECK(stat(link, &link_before) == 0);
}

static void remember_image(void)
{
    CHECK(stat(image_path, &image_before) == 0);
}

static bool is_untouched(const char *path)
{
    struct stat now;

    return stat(path, &now) == 0 && now.st_ino == image_before.st_ino &&
           now.st_mtim.tv_sec == image_before.st_mtim.tv_sec &&
           now.st_mtim.tv_nsec == image_before.st_mtim.tv_nsec;
}

/* An empty image, and a computer that has it. */
static void start_with_image(uint64_t sectors)
{
    make_file(image_path, sectors);
    remember_image();
    start_with(image_path);
}

/* With a file system on it, and a file. */
static void start_with_formatted_image(uint64_t sectors)
{
    static uint8_t work[4096];
    Image image;

    make_file(image_path, sectors);
    image_open(&image, "card.img");
    CHECK(format_card(&image.sectors, FORMAT_FAT32, 1, work, sizeof work) == OK);
    image_close(&image);
    start_with(image_path);
    CHECK(strstr(ASK("write /sd/old gone"), "written\n") != NULL);
}

static void check_answer(const char *command, const char *wanted, int line)
{
    char *answer = ask_shown(command, command, line);

    test_check(strcmp(answer, wanted) == 0, __FILE__, line, command);
    if (strcmp(answer, wanted) != 0)
        test_print(answer);
}
#define ANSWERS(command, wanted) check_answer(command, wanted, __LINE__)

/* The computer starts again, and makes its link again. While Linux closes the old one, it still takes
 * who connects. */
static void join_again(void)
{
    char home[512], link[600];
    struct stat now;

    while (read_more(SOON_US / 1000))
        ;
    close(to_computer);
    seen = text_size; /* the next prompt is of the new start */
    snprintf(home, sizeof home, "%s/computer0/.two-of-hearts", getenv("HOME"));
    snprintf(link, sizeof link, "%s/link", home);
    WAIT_SOON(stat(link, &now) == 0 && (now.st_ino != link_before.st_ino ||
                                        now.st_ctim.tv_sec != link_before.st_ctim.tv_sec ||
                                        now.st_ctim.tv_nsec != link_before.st_ctim.tv_nsec));
    link_before = now;
    to_computer = from_computer = connect_to(home);
    kill(computer, SIGQUIT);
    EXPECT("kshell> ");
}

/* After the restart the card is mounted, empty and takes files, and the PC finds nothing wrong. */
static void check_formatted(bool is_exfat)
{
    Image image;

    WAIT_SOON(strcmp(ASK("ls /sd"), "nothing here\n") == 0);
    ANSWERS("ls /sd", "nothing here\n");
    image_open(&image, "card.img"); /* read before the first file */
    image_check_with_fsck(&image, is_exfat);
    image_close(&image);
    ANSWERS("write /sd/new hello", "6 bytes written\n");
    ANSWERS("cat /sd/new", "hello\n");
    end_with_link();
}

/* From the command to the restart. */
static void format_as_person(const char *command, const char *size, const char *format)
{
    char line[128];

    type(command);
    type("\r");
    snprintf(line, sizeof line, "\nsd is card.img, %s. Everything on it will be lost.\n", size);
    EXPECT(line);
    snprintf(line, sizeof line, "It will be %s. All programs end now", format);
    EXPECT(line);
    EXPECT("Type yes to format: ");
    type("yes\r");
    EXPECT("format: 0%");
    EXPECT("format: 9"); /* a large write may jump over some of them */
    snprintf(line, sizeof line, "sd is formatted, as %s.\nPress a key in the terminal", format);
    EXPECT(line);
    EXPECT("to restart.\n");
    type(" ");
    join_again();
}

static void expect_ready_again(void)
{
    EXPECT("Press a key in the terminal");
    type(" ");
    join_again();
}

static void use_small(void)
{
    start_with_image(64 * MB_SECTORS);
    format_as_person("format sd", "64.0 MB", "FAT32");
    check_formatted(false);
}

static void use_exfat(void)
{
    start_with_formatted_image(100 * MB_SECTORS + 1024);
    format_as_person("format sd exfat", "100.5 MB", "exFAT");
    check_formatted(true);
}

static void use_large(void)
{
    start_with_image(33 * GB_SECTORS);
    type("format sd\r");
    EXPECT("sd is card.img, 33.0 GB. ");
    EXPECT("It will be exFAT.");
    EXPECT("Type yes to format: ");
    type("\r");
    EXPECT("nothing was formatted\n");
    format_as_person("format sd fat32", "33.0 GB", "FAT32");
    check_formatted(false);
}

static void use_no(void)
{
    static const char *const answers[] = { "y\r", "\r", "yes!\r", "YES\r", "yes\x03", "yes\x04" };

    start_with_image(64 * MB_SECTORS);
    for (size_t i = 0; i < sizeof answers / sizeof answers[0]; i++) {
        type("format sd\r");
        EXPECT("Type yes to format: ");
        type(answers[i]);
        EXPECT("\nnothing was formatted\n");
        EXPECT("kshell> ");
    }
    /* A script's command isn't an answer either. */
    type("format sd\r");
    EXPECT("Type yes to format: ");
    type("yes\001help\r");
    EXPECT("\nnothing was formatted\n");
    type("exit\r");
    do /* what is asked while it still closes doesn't count */
        kill(computer, SIGQUIT);
    while (!strstr(text + seen, " since the start\n") && read_more(SOON_US / 1000));
    EXPECT("kshell> ");
    CHECK(is_untouched(image_path));
    end_with_link();
}

static void use_words(void)
{
    static const char usage[] = "usage: format [-y] CARD [fat32|exfat]\n";

    start_with_image(64 * MB_SECTORS);
    ANSWERS("format sd2", "no card can have this name; only sd\n");
    ANSWERS("format -y /sd", "no card can have this name; only sd\n");
    ANSWERS("format", usage);
    ANSWERS("format -y", usage);
    ANSWERS("format sd ntfs", usage);
    ANSWERS("format sd fat32 exfat", usage);
    ANSWERS("format sd -y", usage);
    ANSWERS("format fat32 sd", usage);
    ANSWERS("format sd", "format needs -y in a script\n");
    ANSWERS("format sd exfat", "format needs -y in a script\n");
    type("format -y s\te\t");
    EXPECT("format -y sd exfat ");
    type("\025format \tf\t");
    EXPECT("format sd fat32 ");
    type("\025");
    CHECK(is_untouched(image_path));
    end_with_link();
}

static void use_no_card(void)
{
    start_with(image_path);
    ANSWERS("format -y sd", "there is no card in sd\n");
    end_with_link();
}

static void use_folder(void)
{
    CHECK(mkdir(image_path, 0700) == 0);
    start_with(image_path);
    ANSWERS("format -y sd", "sd is a folder of the PC\n");
    end_with_link();
}

static void use_read_only(void)
{
    make_file(image_path, 64 * MB_SECTORS);
    CHECK(chmod(image_path, 0400) == 0);
    remember_image();
    start_with(image_path);
    ANSWERS("format -y sd", "sd is read-only\n");
    CHECK(is_untouched(image_path));
    end_with_link();
}

static void use_too_small(void)
{
    start_with_image(20 * MB_SECTORS);
    ANSWERS("format -y sd", "sd is too small for FAT32\n");
    ANSWERS("format -y sd exfat", "sd is too small for exFAT\n");
    CHECK(is_untouched(image_path));
    end_with_link();
}

static void use_too_large(void)
{
    start_with_image(UINT64_C(1) << 32);
    ANSWERS("format -y sd", "sd is too large for exFAT\n");
    CHECK(is_untouched(image_path));
    end_with_link();
}

static void use_open_file(void)
{
    start_with_formatted_image(64 * MB_SECTORS);
    ANSWERS("do test write", "ok\n");
    format_as_person("format sd", "64.0 MB", "FAT32");
    check_formatted(false);
}

static void use_swapped(void)
{
    char away[120];

    start_with_image(64 * MB_SECTORS);
    type("format sd\r");
    EXPECT("Type yes to format: ");
    snprintf(away, sizeof away, "%s.away", image_path);
    CHECK(rename(image_path, away) == 0);
    CHECK(is_untouched(away));
    make_file(image_path, 64 * MB_SECTORS);
    remember_image();
    type("yes\r");
    EXPECT("another card is in sd now: nothing was formatted\n");
    expect_ready_again();
    CHECK(is_untouched(image_path));
    CHECK(stat(away, &image_before) == 0 && image_before.st_blocks == 0); /* still only a hole */
    end_with_link();
}

static void use_taken_out(void)
{
    start_with_image(64 * MB_SECTORS);
    type("format sd\r");
    EXPECT("Type yes to format: ");
    CHECK(unlink(image_path) == 0);
    type("yes\r");
    EXPECT("nothing was formatted\n");
    expect_ready_again();
    ANSWERS("format -y sd", "there is no card in sd\n");
    end_with_link();
}

static void use_lost(void)
{
    start_with_image(64 * MB_SECTORS);
    ANSWERS("do test lose 100", "ok\n");
    type("format sd\r");
    EXPECT("Type yes to format: ");
    type("yes\r");
    EXPECT("format: ");
    EXPECT(". It may be without a format now: format it again\n");
    expect_ready_again();
    end_with_link();
}

static void use_crash(void)
{
    start_with_formatted_image(64 * MB_SECTORS);
    type("do test crash\r");
    EXPECT("The kernel crashed: reason 42");
    EXPECT("kshell> ");
    type("format sd\r");
    EXPECT("Type yes to format: ");
    type("no\r");
    EXPECT("nothing was formatted\n");
    format_as_person("format sd exfat", "64.0 MB", "exFAT");
    check_formatted(true);
}

/* The OS has ended, and then kshell itself crashes: an ordinary crash, after which format works. */
static void use_crash_in_format(void)
{
    start_with_image(64 * MB_SECTORS);
    ANSWERS("do test fault 100", "ok\n");
    type("\001format -y sd\r");
    EXPECT("The kernel crashed: in write 100");
    EXPECT("In the thread kshell\n");
    EXPECT("kshell> ");
    format_as_person("format sd", "64.0 MB", "FAT32");
    check_formatted(false);
}

static void restart_by_script(void)
{
    ANSWERS("exit", "exit: not after a crash\n");
    type("\001restart\r");
    join_again();
}

static void use_script(void)
{
    start_with_formatted_image(64 * MB_SECTORS);
    ANSWERS("format -y sd", "sd is formatted, as FAT32.\n");
    ANSWERS("format -y sd exfat", "sd is formatted, as exFAT.\n"); /* the OS has already ended */
    restart_by_script();
    check_formatted(true);
}

static void use_script_after_crash(void)
{
    start_with_image(64 * MB_SECTORS);
    type("do test crash\r");
    EXPECT("The kernel crashed: reason 42");
    EXPECT("kshell> ");
    ANSWERS("format sd", "format needs -y in a script\n");
    ANSWERS("format -y sd", "sd is formatted, as FAT32.\n");
    restart_by_script();
    check_formatted(false);
}

/* ---- */

static const struct {
    const char *name;
    void (*use)(void);
} scenarios[] = {
    { "small", use_small },
    { "exfat", use_exfat },
    { "large", use_large },
    { "no", use_no },
    { "words", use_words },
    { "no-card", use_no_card },
    { "folder", use_folder },
    { "read-only", use_read_only },
    { "too-small", use_too_small },
    { "too-large", use_too_large },
    { "open-file", use_open_file },
    { "swapped", use_swapped },
    { "taken-out", use_taken_out },
    { "lost", use_lost },
    { "crash", use_crash },
    { "crash-in-format", use_crash_in_format },
    { "script", use_script },
    { "script-after-crash", use_script_after_crash },
};
#define SCENARIOS (sizeof scenarios / sizeof scenarios[0])

/* Each user in a process of its own, with its own folder. */
static void run_all(void)
{
    pid_t users[SCENARIOS];

    for (size_t i = 0; i < SCENARIOS; i++) {
        char home[512], wanted[64];

        snprintf(home, sizeof home, "%s/%s", getenv("HOME"), scenarios[i].name);
        snprintf(wanted, sizeof wanted, "user:%s", scenarios[i].name);
        users[i] = fork();
        if (users[i] == 0) {
            mkdir(home, 0700);
            setenv("HOME", home, 1);
            setenv("TEST_CASE", wanted, 1);
            execl("/proc/self/exe", "user", (char *)NULL);
            _exit(1);
        }
    }
    for (size_t i = 0; i < SCENARIOS; i++) {
        int status = -1;

        waitpid(users[i], &status, 0);
        test_check(status == 0, __FILE__, __LINE__, scenarios[i].name);
    }
}

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");

    if (!wanted) {
        run_all();
        test_end();
    }
    if (strcmp(wanted, "computer") == 0) {
        run_computer();
        return;
    }
    for (size_t i = 0; i < SCENARIOS; i++)
        if (strcmp(wanted + strlen("user:"), scenarios[i].name) == 0) {
            images_begin();
            snprintf(image_path, sizeof image_path, "%s/card.img", folder);
            scenarios[i].use();
            images_end();
        }
    test_end();
}
