/* Kshell's edit, by a person at the emulator's link, and in a terminal. The computer is this program
 * again. Its card is a folder of the PC, so that the person can also look at the files. */
#include "database.h"
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "part.h"
#include "pc.h"
#include "process.h"
#include "ramdisk.h"
#include "resolver.h"
#include "rom.h"
#include "script-user.h"

#define MB (1024 * 1024)

/* ---- The computer: /dev/test, with a database whose time changes by itself ---- */

static int64_t volume = 10, now_there = 1000;

static Error list_values(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    if (*inside)
        return ERROR_NOT_FOUND;
    Error e = names_add(names, "volume", NULL);
    return e == OK ? names_add(names, "time", NULL) : e;
}

static Error get_value(Resource *resource, const char *key, DbValue *value)
{
    (void)resource;
    value->type = DB_INT;
    if (strcmp(key, "volume") == 0)
        value->integer = volume;
    else if (strcmp(key, "time") == 0)
        value->integer = now_there++;
    else
        return ERROR_NOT_FOUND;
    return OK;
}

static Error update_values(Resource *resource, const DbChange *changes)
{
    (void)resource;
    for (const DbChange *c = changes; c->action; c++)
        if (c->action != DB_SET || strcmp(c->key, "volume") != 0 || c->value.integer > 100)
            return ERROR_BAD_REQUEST;
    volume = changes->value.integer;
    log_info("test", "%s is %d, and %s", changes->key, (int)volume,
             changes[1].action ? "more" : "nothing else");
    return OK;
}

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource folder = { .type = RESOURCE_FOLDER };
    static Resource values = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value,
                               .update = update_values };
    static Resource fixed = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value };
    static Resource stream = { .type = RESOURCE_STREAM };
    static Resource block = { .type = RESOURCE_BLOCK };

    (void)instance;
    (void)how;
    *resource = !*inside                        ? &folder
                : strcmp(inside, "values") == 0 ? &values
                : strcmp(inside, "fixed") == 0  ? &fixed
                : strcmp(inside, "stream") == 0 ? &stream
                : strcmp(inside, "block") == 0  ? &block
                                                : NULL;
    return *resource ? OK : ERROR_FILE_NOT_FOUND;
}

/* As a program that has the file open as a database. */
static Database *held;

static Error hold(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    return db_open("/sd/held.toml", OPEN_WRITE, &held, NULL, FOREVER);
}

static Error look(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    int64_t number = 0;
    Error e = db_get_int(held, "a", &number);

    (void)part;
    (void)arguments;
    snprintf(answer, size, "a is %d", (int)number);
    return e;
}

static Error let_go(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    return db_close(held);
}

static void restart_screen(void *arg)
{
    (void)arg;
    thread_sleep(500);
    CHECK(driver_restart(&screen_driver.common) == OK);
    for (;;)
        thread_sleep(FOREVER);
}

/* While the person is in the editor. */
static Error restart_soon(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    return thread_create("restart", restart_screen, NULL, 8192, PRIORITY_NORMAL) ? OK : ERROR_NO_MEMORY;
}

static const Action actions[] = {
    { "hold", .run = hold },
    { "look", .run = look },
    { "let-go", .run = let_go },
    { "restart-soon", .run = restart_soon },
    { 0 },
};
static Part part = { .name = "test", .actions = actions };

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
    resolver_add("test", open_test, NULL);
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
    log_info("test", "the computer is ready");
}

/* ---- The person ---- */

#define SAVE "\x13"
#define LEAVE "\x11"
#define CUT "\x0b"
#define PASTE "\x15"
#define DOWN "\033[B"
#define END "\033[F"

static unsigned computer_number; /* which one, for its folder */

static const char *on_pc(const char *name)
{
    static char path[600];

    snprintf(path, sizeof path, "%s/computer%u/.two-of-hearts/sd/%s", getenv("HOME"), computer_number, name);
    return path;
}

static void put(const char *name, const void *contents, size_t size)
{
    FILE *file = fopen(on_pc(name), "w");

    CHECK(file && fwrite(contents, 1, size, file) == size);
    if (file)
        CHECK(fclose(file) == 0);
}
#define PUT(name, contents) put(name, contents, sizeof contents - 1)

static void check_file(const char *name, const char *wanted, int line)
{
    static char got[64 * 1024];
    FILE *file = fopen(on_pc(name), "r");
    size_t size = file ? fread(got, 1, sizeof got - 1, file) : 0;

    if (file)
        fclose(file);
    got[size] = '\0';
    test_check(file && size == strlen(wanted) && strcmp(got, wanted) == 0, __FILE__, line, got);
}
#define FILE_IS(name, wanted) check_file(name, wanted, __LINE__)

static void prompt(void)
{
    EXPECT("kshell> ");
}

/* From the prompt to the open editor. */
static void open_path(const char *path)
{
    type("edit ");
    type(path);
    type("\r");
    EXPECT("Ctrl-S save");
}

static void leave(void)
{
    type(LEAVE);
    prompt();
}

static void leave_without_saving(void)
{
    type(LEAVE);
    EXPECT("Leave without saving? y or n");
    type("y");
    prompt();
}

static void check_refused(const char *path, const char *why, int line)
{
    type("edit ");
    type(path);
    type("\r");
    check_expect(why, line);
    prompt();
}
#define REFUSED(path, why) check_refused(path, why, __LINE__)

/* ---- The tests ---- */

static void test_file(void)
{
    PUT("a.txt", "one\ntwo\n");
    open_path("/sd/a.txt");
    type("X" SAVE);
    EXPECT("saved, 9 bytes");
    FILE_IS("a.txt", "Xone\ntwo\n");
    type(CUT SAVE); /* shorter */
    EXPECT("saved, 4 bytes");
    FILE_IS("a.txt", "two\n");
    type(PASTE PASTE "\xc3\xa3" SAVE); /* longer */
    EXPECT("saved, 16 bytes");
    FILE_IS("a.txt", "Xone\nXone\n\xc3\xa3two\n");
    type("not saved");
    leave_without_saving();
    FILE_IS("a.txt", "Xone\nXone\n\xc3\xa3two\n");

    open_path("/sd/a.txt");
    type(CUT CUT CUT SAVE);
    EXPECT("saved, 0 bytes");
    type("1" SAVE);
    EXPECT("saved, 1 byte");
    leave();
    FILE_IS("a.txt", "1");

    CHECK(strcmp(ASK("write /tmp/a one"), "4 bytes written\n") == 0);
    CHECK(strcmp(ASK("cd /tmp"), "") == 0);
    type("edit a\r");
    EXPECT("a 1:1 of 2");
    type(DOWN "two" SAVE);
    EXPECT("saved, 7 bytes");
    type(LEAVE);
    EXPECT("kshell /tmp> ");
    CHECK(strcmp(ASK("read a"), "one\ntwo\n") == 0);
    CHECK(strcmp(ASK("cd"), "") == 0);
}

static void test_new_file(void)
{
    type("edit /sd/new.txt\r");
    EXPECT("new file");
    type("abc");
    leave_without_saving();
    CHECK(access(on_pc("new.txt"), F_OK) != 0);
    type("edit /sd/new.txt\r");
    EXPECT("new file");
    leave();
    CHECK(access(on_pc("new.txt"), F_OK) != 0);
    type("edit /sd/new.txt\r");
    EXPECT("new file");
    type("abc" SAVE);
    EXPECT("saved, 3 bytes");
    type("d" SAVE);
    EXPECT("saved, 4 bytes");
    leave();
    FILE_IS("new.txt", "abcd");
    REFUSED("/sd/none/new.txt", "/sd/none/new.txt: no such file or folder\n");
    type("edit /rom/new.txt\r");
    EXPECT("new file");
    type("a" SAVE);
    EXPECT("not saved: read-only");
    leave_without_saving();
}

static void test_read_only(void)
{
    PUT("fixed.txt", "fixed\n");
    ASK("set /sd fixed.txt/read_only true");
    open_path("/sd/fixed.txt");
    type("x");
    EXPECT("read only");
    type(DOWN);
    EXPECT("2:1 of 2");
    type(SAVE);
    EXPECT("read only");
    leave();
    FILE_IS("fixed.txt", "fixed\n");
    open_path("/rom/A.txt");
    type("x");
    EXPECT("read only");
    leave();
    open_path("/dev/test/fixed"); /* a module without update */
    type("x");
    EXPECT("read only");
    leave();
}

static void test_refused(void)
{
    static char large[MB + 1];

    REFUSED("/sd", "edit is for files and databases\n");
    REFUSED("/dev/test/stream", "edit is for files and databases\n");
    REFUSED("/dev/test/block", "edit is for files and databases\n");
    REFUSED("", "usage: edit PATH\n");
    PUT("bytes", "ab\0cd");
    REFUSED("/sd/bytes", "/sd/bytes: not text; hexdump shows its bytes\n");
    PUT("bytes", "ab\xff");
    REFUSED("/sd/bytes", "/sd/bytes: not text; hexdump shows its bytes\n");
    CHECK(strcmp(ASK("edit /sd/a.txt"), "edit needs a person\n") == 0);

    memset(large, 'x', sizeof large);
    for (size_t i = 99; i < sizeof large; i += 100)
        large[i] = '\n';
    put("large", large, MB + 1);
    REFUSED("/sd/large", "/sd/large: over 1 MB, too long for edit\n");
    put("large", large, MB);
    open_path("/sd/large");
    type("a");
    EXPECT("no more fits");
    type("\033[3~b" SAVE); /* Delete, and a character in its place */
    EXPECT("saved, 1,048,576 bytes");
    leave();
    FILE *file = fopen(on_pc("large"), "r");
    CHECK(file && fread(large, 1, sizeof large, file) == MB && large[0] == 'b' && large[1] == 'x');
    if (file)
        fclose(file);
    CHECK(remove(on_pc("large")) == 0);
}

/* What a module has: only what was edited gets to it. */
static void test_module(void)
{
    type("edit /dev/test/values\r");
    EXPECT("volume = 10");
    EXPECT("Ctrl-S save");
    type(END "0" SAVE); /* 100 */
    EXPECT("saved, ");
    type("0" SAVE);
    EXPECT("not saved: bad request");
    type("\x7f" "x" SAVE);
    EXPECT("not saved: line 1 isn't valid TOML");
    type(END "\x7f\x7f" SAVE); /* 10 */
    EXPECT("saved, ");
    type("9999");
    leave_without_saving();
    char *lines = ASK("log");
    CHECK(strstr(lines, "volume is 100, and nothing else\n"));
    CHECK(strstr(lines, "volume is 10, and nothing else\n"));
    CHECK(strstr(ASK("read /dev/test/values"), "volume = 10\n"));

    type("edit /dev/test/values\r"); /* and a close after a save that failed doesn't try again */
    EXPECT("Ctrl-S save");
    type(END "x" SAVE);
    EXPECT("not saved: line 1");
    leave_without_saving();
    CHECK(strstr(ASK("read /dev/test/values"), "volume = 10\n"));
}

/* A file that a program has open as a database. */
static void test_held(void)
{
    PUT("held.toml", "a = 1\nb = 2\n");
    CHECK(strcmp(ASK("do test hold"), "ok\n") == 0);
    open_path("/sd/held.toml");
    type(END "2" SAVE);
    EXPECT("saved, 13 bytes");
    type(DOWN "=" SAVE);
    EXPECT("not saved: line 2 isn't valid TOML");
    leave_without_saving();
    CHECK(strcmp(ASK("do test look"), "a is 12\n") == 0);
    FILE_IS("held.toml", "a = 12\nb = 2\n");
    CHECK(strcmp(ASK("do test let-go"), "ok\n") == 0);
}

/* Nobody has them open: they are saved with their mistakes. */
static void test_mistakes(void)
{
    PUT("m.toml", "a = 1\nb = 2\n");
    open_path("/sd/m.toml");
    type(DOWN "=" SAVE);
    EXPECT("saved, but line 2 isn't valid TOML");
    FILE_IS("m.toml", "a = 1\n=b = 2\n");
    type("\033[3~" SAVE); /* the cursor went to the line */
    EXPECT("saved, 12 bytes");
    leave();
    FILE_IS("m.toml", "a = 1\nb = 2\n");
    PUT("m.json", "{\n}\n");
    open_path("/sd/m.json");
    type(DOWN "," SAVE);
    EXPECT("saved, but line 2 isn't valid JSON");
    leave();
    PUT("m.txt", "=\n");
    open_path("/sd/m.txt");
    type("=" SAVE);
    EXPECT("saved, 3 bytes");
    leave();
}

static void test_full(void)
{
    char wanted[32];

    CHECK(strcmp(ASK("write /tmp/full 123456789012345678901234567890123456789012345678901234567890"),
                 "61 bytes written\n") == 0);
    snprintf(wanted, sizeof wanted, "%u", 4000000000u);
    CHECK(strstr(ASK("set ramdisk.keep_free 4000000000"), wanted));
    open_path("/tmp/full");
    type(CUT);
    for (int i = 0; i < 200; i++)
        type(PASTE);
    EXPECT("201:1 of ");
    type(SAVE);
    EXPECT("not saved: ");
    EXPECT(" space");
    type("\033[A"); /* the text is still there */
    EXPECT("200:1 of 201");
    leave_without_saving();
    CHECK(strcmp(ASK("read /tmp/full"),
                 "123456789012345678901234567890123456789012345678901234567890\n") == 0);
    ASK("set ramdisk.keep_free 2097152");
}

static void test_interrupted(void)
{
    PUT("i.txt", "first line\n");
    CHECK(strcmp(ASK("do test restart-soon"), "ok\n") == 0);
    open_path("/sd/i.txt");
    type("ab");
    EXPECT("1:3 of 2");
    EXPECT("abfirst line"); /* all again, when the screen came back */
    EXPECT("1:3 of 2");

    size_t before = seen;
    type("\001show\r"); /* a script: it gets no answer, and the text stays */
    thread_sleep(200);
    type("c" SAVE);
    EXPECT("saved, 14 bytes");
    CHECK(strstr(text + before, "\002") == NULL && strstr(text + before, "restart-soon") == NULL);
    leave();
    FILE_IS("i.txt", "abcfirst line\n");
}

/* All that edit took is given back. */
static void test_memory(void)
{
    static char before[1000];

    REFUSED("/sd/bytes", "not text");
    snprintf(before, sizeof before, "%s", ASK("heap"));
    for (int i = 0; i < 3; i++) {
        open_path("/sd/a.txt");
        type("a" CUT PASTE SAVE);
        EXPECT("saved, ");
        leave();
        REFUSED("/sd/bytes", "not text");
        REFUSED("/sd/none/a", "no such");
    }
    CHECK(strcmp(ASK("heap"), before) == 0);
}

/* Its Ctrl-S and Ctrl-Q would stop and continue what it shows. */
static void test_terminal(void)
{
    computer_number++;
    start_with_terminal();
    size_answer = "\033[24;80R";
    EXPECT(" ready\n");
    type("\x1c"); /* Ctrl-\ */
    prompt();
    PUT("t.txt", "text\n");
    open_path("/sd/t.txt");
    type("a" SAVE);
    EXPECT("saved, 6 bytes");
    leave();
    FILE_IS("t.txt", "atext\n");
    type("\x03");
    check_end();
    close_terminal();
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_link();
    test_file();
    test_new_file();
    test_read_only();
    test_refused();
    test_module();
    test_held();
    test_mistakes();
    test_full();
    test_interrupted();
    test_memory();
    end_with_link();
    test_terminal();
    test_end();
}
