/* Kshell's cp and mv, by a script and by a person. The computer is this program again, with two cards in
 * memory: /sd2, whose driver can be slow, and /sd3, which is small. /sd is the emulator's own, a folder of the PC. */
#include "../kernel/copy-places.h"
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "part.h"
#include "pc.h"
#include "process.h"
#include "ramdisk.h"
#include "rom.h"
#include "script-user.h"

/* ---- The computer ---- */

static atomic_uint delay_ms; /* of each read of a card */

static Error read_slowly(Device *d, uint64_t sector, uint32_t count, void *to)
{
    unsigned ms = atomic_load(&delay_ms);

    if (ms > 0)
        thread_sleep(ms);
    return read_memory(d, sector, count, to);
}

static Error set_delay(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)answer;
    (void)size;
    atomic_store(&delay_ms, (unsigned)atoi(arguments[0].text));
    return OK;
}

static const Value delay_arguments[] = { { "MS", .type = VALUE_TEXT }, { 0 } };
static const Action actions[] = {
    { "delay", .arguments = delay_arguments, .run = set_delay },
    { 0 },
};
static Part part = { .name = "test", .actions = actions };

static void put_card(Memory *card, uint32_t sectors, const char *path)
{
    make_card(card, sectors, 4);
    put_in(card);
    wait_for(path);
}

static void run_computer(void)
{
    static char rom[512];

    snprintf(rom, sizeof rom, "%s/test/kernel/rom.img", getenv("BUILD"));
    rom_image_open(rom);
    processes_init();
    resolver_init();
    ramdisk_init();
    rom_init();
    fs_init();
    part_register(&part);
    driver.read = read_slowly;
    drivers_start(drivers);
    fs_start();
    put_card(&cards[0], 12000, "/sd2");
    put_card(&cards[1], 1000, "/sd3");
    make_file("/sd2/large", 4 * MB, 1);
    make_file("/tmp/middle", MB + MB / 2, 1);
    make("/sd2", "many", "folder", NULL);
    for (int i = 0; i < 30; i++) {
        char path[40];

        snprintf(path, sizeof path, "/sd2/many/%d", i);
        make_file(path, 10, i);
    }
    make("/tmp", "nowhere", "link", "/tmp/none");
    kshell_init();
    log_info("test", "the computer is ready");
}

/* ---- What both see ---- */

static void check_answer(const char *command, const char *wanted, int line)
{
    char *answer = ask_shown(command, command, line);

    test_check(strcmp(answer, wanted) == 0, __FILE__, line, command);
    if (strcmp(answer, wanted) != 0)
        test_print(answer);
}
#define ANSWERS(command, wanted) check_answer(command, wanted, __LINE__)
#define IS_GONE(path) ANSWERS("read " path, path ": no such file or folder\n")
#define IS_EMPTY(path) ANSWERS("ls " path, "nothing here\n")

static void write_file(const char *path, const char *line)
{
    char command[100];

    snprintf(command, sizeof command, "write %s %s", path, line);
    CHECK(strstr(ASK(command), "written\n") != NULL);
}

/* ---- By a script ---- */

static void test_files(void)
{
    write_file("/tmp/a", "one");
    ANSWERS("cp /tmp/a /tmp/b", "4 bytes copied\n");
    ANSWERS("read /tmp/b", "one\n");
    ANSWERS("mv /tmp/b /tmp/c", "moved\n");
    IS_GONE("/tmp/b");
    ANSWERS("mv /tmp/c /sd/c", "moved\n"); /* another device */
    IS_GONE("/tmp/c");
    ANSWERS("read /sd/c", "one\n");
    ANSWERS("cp /tmp/middle /sd/m", "1536.0 KB copied\n");
    ANSWERS("rm /sd/m", "");
    ANSWERS("rm /sd/c", "");

    /* From the current folder. */
    ANSWERS("cd /tmp", "");
    ANSWERS("cp a \"two words\"", "4 bytes copied\n");
    ANSWERS("mv \"two words\" ../sd", "moved\n");
    ANSWERS("read \"/sd/two words\"", "one\n");
    ANSWERS("rm \"/sd/two words\"", "");
    ANSWERS("cd", "");
}

static void test_into_folders(void)
{
    ANSWERS("mkdir /tmp/d", "");
    ANSWERS("cp /tmp/a /tmp/d", "4 bytes copied\n");
    ANSWERS("read /tmp/d/a", "one\n");
    ANSWERS("cp /tmp/a /tmp/d/", "/tmp/d/a exists; cp -f replaces it\n");
    ANSWERS("cp /tmp/a /tmp/d/x", "4 bytes copied\n");

    ANSWERS("cp /tmp/d /sd/", "8 bytes copied\n");
    ANSWERS("read /sd/d/x", "one\n");
    ANSWERS("mv /sd/d /tmp/d", "moved\n");
    ANSWERS("read /tmp/d/d/a", "one\n");
    ANSWERS("mv /tmp/d/d /tmp/e", "moved\n");
    ANSWERS("read /tmp/e/a", "one\n");
    IS_GONE("/tmp/d/d");

    /* A folder with something in it is never replaced. */
    ANSWERS("mkdir /tmp/e/d", "");
    write_file("/tmp/e/d/z", "z");
    ANSWERS("cp /tmp/d /tmp/e", "/tmp/e/d: folder not empty\n");
    ANSWERS("cp -f /tmp/d /tmp/e", "/tmp/e/d: folder not empty\n");
    ANSWERS("rm /tmp/e/d/z", "");
    ANSWERS("cp /tmp/d /tmp/e", "/tmp/e/d exists; cp -f replaces it\n");
    ANSWERS("cp -f /tmp/d /tmp/e", "8 bytes copied\n");
    ANSWERS("read /tmp/e/d/x", "one\n");

    /* A file and a folder. */
    ANSWERS("mkdir /tmp/e/f", "");
    write_file("/tmp/f", "f");
    ANSWERS("cp /tmp/f /tmp/e", "/tmp/e/f: is a folder\n");
    ANSWERS("cp -f /tmp/f /tmp/e", "/tmp/e/f: is a folder\n");
    ANSWERS("mv /tmp/d /tmp/f", "/tmp/f: not a folder\n");
    ANSWERS("rm /tmp/f", "");

    /* The current folder. */
    ANSWERS("cd /tmp/e", "");
    ANSWERS("mv . /tmp/g", "moved\n");
    ANSWERS("ls", "/tmp/e: no such file or folder\n");
    ANSWERS("cd /tmp/g/d", "");
    ANSWERS("cp x ../y", "4 bytes copied\n");
    ANSWERS("cp x ..", "/tmp/g/x exists; cp -f replaces it\n");
    ANSWERS("read /tmp/g/y", "one\n");
    ANSWERS("cd", "");
}

static void test_links(void)
{
    ANSWERS("cp /tmp/nowhere /tmp/n", "/tmp/nowhere: no such file or folder\n");
    ANSWERS("mv /tmp/nowhere /sd", "moved\n");
    CHECK(strstr(ASK("ls /sd"), "-> /tmp/none") != NULL);
}

static void test_same(void)
{
    ANSWERS("cp /tmp/a /tmp/a", "/tmp/a: bad request\n");
    ANSWERS("cp -f /tmp/a /tmp/a", "/tmp/a: bad request\n");
    ANSWERS("mv /tmp/a /tmp", "/tmp/a: bad request\n");
    ANSWERS("cp /tmp/d /tmp/d", "/tmp/d/d: bad request\n"); /* into itself */
    write_file("/sd2/name", "n");
    ANSWERS("cp /sd2/name /sd2/NAME", "/sd2/NAME: bad request\n");
    ANSWERS("mv /sd2/name /sd2/NAME", "moved\n"); /* only the capitals */
    CHECK(strstr(ASK("ls /sd2"), "NAME") && !strstr(ASK("ls /sd2"), " name"));
    ANSWERS("rm /sd2/name", "");
}

static void test_replace(void)
{
    write_file("/tmp/b", "other");
    ANSWERS("cp /tmp/a /tmp/b", "/tmp/b exists; cp -f replaces it\n");
    ANSWERS("mv /tmp/a /tmp/b", "/tmp/b exists; mv -f replaces it\n");
    ANSWERS("read /tmp/b", "other\n");
    ANSWERS("cp -f /tmp/a /tmp/b", "4 bytes copied\n");
    ANSWERS("read /tmp/b", "one\n");
    ANSWERS("mv -f /tmp/b /tmp/a", "moved\n");
    IS_GONE("/tmp/b");
    ANSWERS("read /tmp/a", "one\n");
}

static void test_refused(void)
{
    ANSWERS("cp /tmp/none /tmp/b", "/tmp/none: no such file or folder\n");
    ANSWERS("mv /tmp/none /tmp/b", "/tmp/none: no such file or folder\n");
    ANSWERS("cp /tmp/a /tmp/none/b", "/tmp/none/b: no such file or folder\n");
    ANSWERS("cp -f /tmp/a /tmp/none/b", "/tmp/none/b: no such file or folder\n");
    ANSWERS("cp /tmp/a /tmp/none/", "/tmp/none: not a folder\n");
    ANSWERS("cp /tmp/a /tmp/a/", "/tmp/a: not a folder\n");
    ANSWERS("cp /tmp/a /tmp/a/b", "/tmp/a/b: not a folder\n");
    ANSWERS("cp /tmp/a /", "/a: read-only\n");
    ANSWERS("cp /tmp/a /rom", "/rom/a: read-only\n");
    ANSWERS("mv /rom/A.txt /tmp", "/rom/A.txt: read-only\n");
    IS_GONE("/tmp/A.txt");
    ANSWERS("mv /sd /tmp", "/sd: read-only\n");
    ANSWERS("cp / /tmp", "/: bad request\n");
    ANSWERS("cp /tmp/middle /sd3", "/sd3/middle: no space left\n");
    IS_EMPTY("/sd3");
    ANSWERS("cp /tmp/a", "usage: cp [-f] FROM TO\n");
    ANSWERS("cp -f /tmp/a", "usage: cp [-f] FROM TO\n");
    ANSWERS("mv /tmp/a /tmp/b /tmp/c", "usage: mv [-f] FROM TO\n");
}

/* ---- By a person ---- */

static void prompt(void)
{
    EXPECT("kshell> ");
}

static void answer_question(const char *command, const char *key, const char *wanted)
{
    type(command);
    EXPECT("Replace /tmp/b? y or n");
    type(key);
    EXPECT(wanted);
    prompt();
}

static void test_questions(void)
{
    write_file("/tmp/b", "other");
    answer_question("cp /tmp/a /tmp/b\r", "n", "nothing was copied\n");
    answer_question("cp /tmp/a /tmp/b\r", "\033", "nothing was copied\n");
    answer_question("mv /tmp/a /tmp/b\r", "\r", "nothing was moved\n");
    ANSWERS("read /tmp/b", "other\n");
    answer_question("cp /tmp/a /tmp/b\r", "y", "4 bytes copied\n");
    ANSWERS("read /tmp/b", "one\n");
    answer_question("mv /tmp/a /tmp/b\r", "y", "moved\n");
    IS_GONE("/tmp/a");
}

static void test_tab(void)
{
    type("cp /tmp/mid\t/sd\t\025"); /* and Ctrl-U */
    EXPECT("cp /tmp/middle ");
    EXPECT("/sd");
    type("mv -f /tmp/mid\t\025");
    EXPECT("mv -f /tmp/middle ");
}

static void test_progress(void)
{
    size_t before = seen;

    ANSWERS("do test delay 40", "ok\n");
    type("cp /sd2/large /tmp/large\r");
    EXPECT("cp: ");
    EXPECT("%, ");
    EXPECT(" of 4096.0 KB. Ctrl-C cancels");
    type("\x03");
    EXPECT("cancelled, nothing was copied\n");
    prompt();
    CHECK(!strstr(text + before, "taking long"));
    IS_GONE("/tmp/large");
    CHECK(!strstr(ASK("ls /tmp"), "copying"));

    type("mv /sd2/large /tmp/large\r");
    EXPECT(" of 4096.0 KB. Ctrl-C cancels");
    type("\x03");
    EXPECT("cancelled, nothing was moved\n");
    prompt();
    IS_GONE("/tmp/large");
    ANSWERS("do test delay 0", "ok\n");
    CHECK(strstr(ASK("ls /sd2"), "4,194,304"));
}

static void test_too_late(void)
{
    ANSWERS("do test delay 5", "ok\n");
    type("mv /sd2/many /tmp\r");
    EXPECT("mv: finishing");
    type("\x03");
    EXPECT("mv: too late to cancel");
    EXPECT("moved\n");
    prompt();
    ANSWERS("do test delay 0", "ok\n");
    CHECK(strstr(ASK("ls /tmp/many"), " 29"));
    ANSWERS("ls /sd2/many", "/sd2/many: no such file or folder\n");
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_link();
    test_files();
    test_into_folders();
    test_links();
    test_same();
    test_replace();
    test_refused();
    test_questions();
    test_tab();
    test_progress();
    test_too_late();
    end_with_link();
    test_end();
}
