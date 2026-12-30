/* Kshell's cat, hexdump and write: on /tmp, on streams in memory, and on a database, a block and a
 * read-only place of the test. */
#include <stdlib.h>

#include "database.h"
#include "kshell/output.h"
#include "memory-stream.h"
#include "ramdisk.h"
#include "rom.h"
#include "stream.h"

#define KB 1024

/* ---- Files ---- */

static void put_file(const char *path, const void *contents, size_t size)
{
    Stream *stream;

    CHECK(stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, FOREVER) == OK);
    CHECK(stream_write(stream, contents, size, NULL, FOREVER) == OK);
    CHECK(stream_close(stream) == OK);
}
#define PUT(path, text) put_file(path, text, sizeof text - 1)

static bool file_is(const char *path, const char *wanted)
{
    static char text[1024];
    size_t got = 0;
    Stream *stream;

    if (stream_open(path, OPEN_READ, &stream, FOREVER) != OK)
        return false;
    stream_read(stream, text, sizeof text, &got, FOREVER);
    stream_close(stream);
    return got == strlen(wanted) && memcmp(text, wanted, got) == 0;
}

/* ---- /dev/test: streams, a database and a block ---- */

static Resource *queue; /* /dev/test/queue */
static int number = 40;  /* the value of /dev/test/values */

static Error list_values(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    return *inside ? ERROR_NOT_FOUND : names_add(names, "volume", NULL);
}

static Error get_value(Resource *resource, const char *key, DbValue *value)
{
    (void)resource;
    if (strcmp(key, "volume") != 0)
        return ERROR_NOT_FOUND;
    value->type = DB_INT;
    value->integer = number;
    return OK;
}

static Error update_values(Resource *resource, const DbChange *changes)
{
    (void)resource;
    (void)changes;
    number = 0; /* nothing here may change it */
    return OK;
}

#define BLOCK_SIZE 40

static Error read_block(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    (void)resource;
    *got = position >= BLOCK_SIZE ? 0 : BLOCK_SIZE - (size_t)position;
    if (*got > size)
        *got = size;
    memset(to, 'b', *got);
    return OK;
}

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource folder = { .type = RESOURCE_FOLDER };
    static Resource values = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value,
                               .update = update_values };
    static Resource block = { .type = RESOURCE_BLOCK, .read_at = read_block };

    (void)instance;
    (void)how;
    *resource = !*inside                        ? &folder
                : strcmp(inside, "values") == 0 ? &values
                : strcmp(inside, "block") == 0  ? &block
                : strcmp(inside, "queue") == 0  ? queue
                                                : NULL;
    if (*resource == queue && queue)
        memory_stream_use(queue);
    return *resource ? OK : ERROR_FILE_NOT_FOUND;
}

static void begin_queue(MemoryStreamOptions options)
{
    CHECK(memory_stream_create(&options, &queue) == OK);
}

static void end_queue(void)
{
    memory_stream_remove(queue);
    queue = NULL;
}

static void send(const void *message, size_t size)
{
    Stream *stream;

    CHECK(stream_open("/dev/test/queue", OPEN_WRITE, &stream, 0) == OK);
    CHECK(stream_write(stream, message, size, NULL, 0) == OK);
    CHECK(stream_close(stream) == OK);
}

/* ---- cat ---- */

static void test_cat_file(void)
{
    static char large[KB * KB];

    PUT("/tmp/f", "");
    PRINTS("read /tmp/f", "!read: no such command; help lists them\n"); /* its old name */
    PRINTS("cat /tmp/f", "empty\n");
    PRINTS("cat -f /tmp/f", "empty\n");
    PUT("/tmp/f", "one\ntwo\n");
    PRINTS("cat /tmp/f", "one\ntwo\n");
    PUT("/tmp/f", "one\ntwo");
    PRINTS("cat /tmp/f", "one\ntwo\n");
    PUT("/tmp/f", "a\tb\n12345678\tc\r\n\td\re\n");
    PRINTS("cat /tmp/f", "a       b\n12345678        c\n        d?e\n");
    PRINTS("cd /tmp", "");
    PRINTS("cat f", "a       b\n12345678        c\n        d?e\n");
    PRINTS("cd", "");

    PRINTS("cat /tmp/none", "!/tmp/none: no such file or folder\n");
    PRINTS("cat /tmp", "!/tmp: is a folder\n");
    PRINTS("cat", "!usage: cat [-f] PATH\n");
    PRINTS("cat -f", "!usage: cat [-f] PATH\n");
    PRINTS("cat /tmp/f /tmp/f", "!usage: cat [-f] PATH\n");
    PRINTS("cat /dev/test/block", "!/dev/test/block: a block; hexdump shows its bytes\n");

    /* A character between two pieces, and a carriage return. */
    memset(large, 'x', sizeof large);
    memcpy(large + 4094, "\u20ac", 3);
    memcpy(large + 8191, "\r\nend", 5);
    put_file("/tmp/f", large, 8196);
    PRINTS("cat /tmp/f", NULL);
    CHECK(last_output.size == 8196 && memcmp(last_output.text, large, 8191) == 0);
    CHECK(memcmp(last_output.text + 8191, "\nend\n", 5) == 0);

    /* More than fits: only what would show has to be text. */
    memset(large, 'x', sizeof large);
    large[sizeof large - 1] = '\0';
    put_file("/tmp/f", large, sizeof large);
    PRINTS("cat /tmp/f", NULL);
    CHECK(last_output.size > KSHELL_OUTPUT_SIZE && printed("(the rest didn't fit in "));
    put_file("/tmp/f", large, KSHELL_OUTPUT_SIZE); /* just fits */
    PRINTS("cat /tmp/f", NULL);
    CHECK(last_output.size == KSHELL_OUTPUT_SIZE + 1 && !printed("(the rest"));
    put_file("/tmp/f", large, KSHELL_OUTPUT_SIZE + 1);
    PRINTS("cat /tmp/f", NULL);
    CHECK(printed("(the rest didn't fit in "));
}

#define NOT_TEXT "!/tmp/f: not text; cat -f shows it anyway, hexdump its bytes\n"

static void test_cat_not_text(void)
{
    PUT("/tmp/f", "ab\0cd");
    PRINTS("cat /tmp/f", NOT_TEXT);
    PRINTS("cat -f /tmp/f", "ab?cd\n");
    PUT("/tmp/f", "a\x10\x19z\x1f\x1b[0m");
    PRINTS("cat /tmp/f", NOT_TEXT);
    PRINTS("cat -f /tmp/f", "a??z??[0m\n"); /* and not in red */
    PUT("/tmp/f", "a\xff\xe2\x82z\x7f\xc2\x85");
    PRINTS("cat /tmp/f", NOT_TEXT);
    PRINTS("cat -f /tmp/f", "a???z??\n");
    PUT("/tmp/f", "cut\xe2\x82");
    PRINTS("cat /tmp/f", NOT_TEXT);
    PRINTS("cat -f /tmp/f", "cut??\n");
}

static void test_cat_stream(void)
{
    static char message[5000];
    int lines = 0, shown = 0, reads = 0;

    memset(message, 'm', sizeof message);
    begin_queue((MemoryStreamOptions){ .message = 5000, .queue = 512 * KB });
    PRINTS("cat /dev/test/queue", "nothing waiting\n");
    send("one", 3);
    send("two\n", 4);
    send("", 0);
    send("\xe2\x82", 2);
    send("\xac", 1);
    PRINTS("cat -f /dev/test/queue", "one\ntwo\n\n??\n?\n");
    PRINTS("cat /dev/test/queue", "nothing waiting\n");
    send("a\0b", 3);
    PRINTS("cat /dev/test/queue",
           "a?b\nnot all of it was text: a ? may be a byte that isn't\n");

    send("before", 6);
    send(message, 4097);
    PRINTS("cat /dev/test/queue",
           "before\n!a message of 4097 bytes is next: too long, at most 4096\n");
    PRINTS("cat /dev/test/queue", "!a message of 4097 bytes is next: too long, at most 4096\n");
    end_queue();

    /* More than fits: all come, in several reads. */
    begin_queue((MemoryStreamOptions){ .message = 5000, .queue = 512 * KB });
    for (int i = 0; i < 300; i++)
        send(message, 1000);
    do {
        PRINTS("cat /dev/test/queue", NULL);
        CHECK(!printed("(the rest"));
        shown = 0;
        for (size_t i = 0; i + 1000 < last_output.size; i++)
            if (last_output.text[i] == 'm' && last_output.text[i + 999] == 'm' &&
                last_output.text[i + 1000] == '\n')
                shown++;
        lines += shown;
    } while (shown > 0 && ++reads < 20);
    CHECK(lines == 300 && reads > 2);
    end_queue();

    /* Bytes, and older ones that were lost. */
    begin_queue((MemoryStreamOptions){ .queue = 16 * KB });
    for (int i = 0; i < 3; i++)
        send(message, 3000);
    PRINTS("cat /dev/test/queue", NULL);
    CHECK(last_output.size == 9001);
    end_queue();
    begin_queue((MemoryStreamOptions){ .everyone = true, .keep = true, .message = 10 });
    send("kept", 4);
    PRINTS("cat /dev/test/queue", "kept\n");
    PRINTS("cat /dev/test/queue", "kept\n");
    end_queue();
}

/* ---- hexdump ---- */

static void test_hexdump(void)
{
    static char large[200 * KB];
    char command[64];
    unsigned long long next = 0;

    PUT("/tmp/f", "");
    PRINTS("hexdump /tmp/f", "empty\n");
    PUT("/tmp/f", "A");
    PRINTS("hexdump /tmp/f",
           "00000000  41                                               A\n");
    PUT("/tmp/f", "0123456789abcdef");
    PRINTS("hexdump /tmp/f",
           "00000000  30 31 32 33 34 35 36 37 38 39 61 62 63 64 65 66  0123456789abcdef\n");
    PUT("/tmp/f", "0123456789abcdef\n");
    PRINTS("hexdump /tmp/f",
           "00000000  30 31 32 33 34 35 36 37 38 39 61 62 63 64 65 66  0123456789abcdef\n"
           "00000010  0a                                               .\n");
    PRINTS("hexdump /tmp/f 0xe",
           "0000000e  65 66 0a                                         ef.\n");
    PRINTS("hexdump /tmp/f 15",
           "0000000f  66 0a                                            f.\n");
    PRINTS("hexdump /tmp/f 17", "!nothing there: it has 17 bytes\n");
    PRINTS("hexdump /tmp/f 1000000000000", "!nothing there: it has 17 bytes\n");
    PRINTS("hexdump /tmp/f ten", "!ten: not a number, decimal or with 0x\n");
    PRINTS("hexdump /tmp/f -1", "!-1: not a number, decimal or with 0x\n");
    PRINTS("hexdump /tmp", "!/tmp: is a folder\n");
    PRINTS("hexdump /tmp/none", "!/tmp/none: no such file or folder\n");
    PRINTS("hexdump /dev/test/block 32",
           "00000020  62 62 62 62 62 62 62 62                          bbbbbbbb\n");
    PRINTS("hexdump /dev/test/block 40", "nothing there\n");
    PRINTS("hexdump /dev/test/values",
           "00000000  76 6f 6c 75 6d 65 20 3d 20 34 30 0a              volume = 40.\n");

    /* All of a large one, in several times. */
    put_file("/tmp/f", large, sizeof large);
    int times = 0;
    do {
        snprintf(command, sizeof command, "hexdump /tmp/f 0x%llx", next);
        PRINTS(command, NULL);
        CHECK(!printed("(the rest"));
        static char text[KSHELL_OUTPUT_SIZE + 1];
        memcpy(text, last_output.text, last_output.size);
        text[last_output.size] = '\0';
        char *more = strstr(text, "goes on at 0x");
        unsigned long long from = next;
        next = more ? strtoull(more + strlen("goes on at "), NULL, 16) : 0;
        CHECK(!more || (next > from + 20 * KB && next % 16 == 0));
    } while (next > 0 && ++times < 20);
    CHECK(times > 5 && printed("00031ff0  "));

    begin_queue((MemoryStreamOptions){ .message = 100 });
    PRINTS("hexdump /dev/test/queue", "nothing waiting\n");
    send("A", 1);
    send("", 0);
    send("\0", 1);
    PRINTS("hexdump /dev/test/queue 1",
           "!a stream shows only what is waiting, without START\n");
    PRINTS("hexdump /dev/test/queue",
           "00000000  41                                               A\n"
           "00000001                                                   \n"
           "00000001  00                                               .\n");
    end_queue();
}

/* ---- write ---- */

static void test_write(void)
{
    char got[10];
    size_t size;
    Stream *stream;
    Database *db;

    PRINTS("write /tmp/new.toml \"a = 1\"", "6 bytes written\n");
    PRINTS("write /tmp/new.toml b=2", "4 bytes written\n");
    CHECK(file_is("/tmp/new.toml", "a = 1\nb=2\n"));
    PRINTS("cat /tmp/new.toml", "a = 1\nb=2\n");
    CHECK(db_open("/tmp/new.toml", OPEN_WRITE, &db, NULL, 0) == OK); /* nothing was left open */
    CHECK(db_close(db) == OK);
    PRINTS("write /tmp/empty \"\"", "1 byte written\n");
    PRINTS("write /tmp/new.toml a b", "!a text with spaces goes between quotes\n");
    PRINTS("write /tmp/new.toml", "!usage: write PATH TEXT...\n");
    PRINTS("write /tmp/none/x a", "!/tmp/none/x: no such file or folder\n");
    PRINTS("write /tmp a", "!/tmp: is a folder\n");
    PRINTS("write /rom/x a", NULL);
    CHECK(printed("/rom/x: ") && !printed("written"));
    PRINTS("write /dev/test/values a", "!/dev/test/values: a database; use set or edit\n");
    CHECK(number == 40);
    PRINTS("write /dev/test/block a", NULL);
    CHECK(printed("/dev/test/block: ") && !printed("written"));

    begin_queue((MemoryStreamOptions){ .message = 10, .queue = 10 });
    PRINTS("write /dev/test/queue \"two w\"", "5 bytes written\n");
    CHECK(stream_open("/dev/test/queue", OPEN_READ, &stream, 0) == OK);
    CHECK(stream_read(stream, got, sizeof got, &size, 0) == OK);
    CHECK(size == 5 && memcmp(got, "two w", 5) == 0);
    stream_close(stream);
    PRINTS("write /dev/test/queue 12345678901", "!/dev/test/queue: bad request\n");
    for (int i = 0; i < 20; i++)
        PRINTS("write /dev/test/queue 1234567890", NULL);
    PRINTS("write /dev/test/queue 1234567890", "!no room now; run lets the programs read\n");
    end_queue();
    begin_queue((MemoryStreamOptions){ .queue = 8 });
    PRINTS("write /dev/test/queue 1234567890",
           "only 8 bytes written\n!no room now; run lets the programs read\n");
    PRINTS("cat /dev/test/queue", "12345678\n");
    end_queue();
}

/* ---- Tab ---- */

static void check_tab(int at, const char *before, const char *after)
{
    static KshellLine line;

    line_set(&line, before);
    command_complete(kshell_commands, &line);
    test_check(strcmp(line.text, after) == 0, __FILE__, at, line.text);
}
#define TAB(before, after) check_tab(__LINE__, before, after)

static void test_tab(void)
{
    TAB("cat /tmp/ne", "cat /tmp/new.toml ");
    TAB("cat -f /tmp/ne", "cat -f /tmp/new.toml ");
    TAB("cat /tmp/ne /tmp/ne", "cat /tmp/ne /tmp/ne");
    TAB("hexdump /tmp/ne", "hexdump /tmp/new.toml ");
    TAB("write /tmp/ne", "write /tmp/new.toml ");
    TAB("write /tmp/new.toml /tmp/ne", "write /tmp/new.toml /tmp/ne");
}

void kernel_main(void)
{
    resolver_init();
    ramdisk_init();
    rom_init();
    Place *test = resolver_add("test", open_test, NULL);
    PUT("/tmp/f", "");
    PRINTS("cat /tmp/f", NULL);
    size_t free_before = mem_free_size();

    PRINTS("cat /dev/test/values", "volume = 40\n");
    test_cat_file();
    test_cat_not_text();
    test_cat_stream();
    test_hexdump();
    PUT("/tmp/f", "");
    CHECK(mem_free_size() == free_before);
    test_write();
    test_tab();
    free_before = mem_free_size();
    PRINTS("cat /tmp/new.toml", NULL);
    PRINTS("hexdump /tmp/new.toml", NULL);
    PRINTS("write /tmp/none/x a", NULL);
    CHECK(mem_free_size() == free_before);
    resolver_remove(test);
    test_end();
}
