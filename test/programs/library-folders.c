/* base2h, folders and links, by a program that uses the library: test/kernel/library-base2h.c starts it. The first
 * argument is a letter that says which. Returns 0, or the line of the first thing that wasn't as it should, which it
 * also logs. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define FOLDER "/tmp/folders"
#define MANY 300

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static B2hFileInfo item, other; /* too large for the stack of every function */
static char longest[1100], target[1100];

static Error put(const char *path, const char *text)
{
    Block *block;
    Error e = res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block);

    if (e != OK)
        return e;
    e = res2h_block_write(block, 0, text, strlen(text), NULL);
    res2h_block_close(block);
    return e;
}

static bool is(const char *path, B2hFileType type, uint64_t size)
{
    return b2h_file_info(path, &item) == OK && item.type == type && item.size == size;
}

static Error info(const char *path)
{
    return b2h_file_info(path, &item);
}

static Error open_error(const char *path)
{
    B2hFolder *folder = (B2hFolder *)1;
    Error e = b2h_folder_open(path, &folder);

    if (e == OK)
        b2h_folder_close(folder);
    else if (folder)
        return ERROR_TEST_FAILED;
    return e;
}

/* Lists the folder, and looks for the name, which is left in `item`. The count of all of it in *count, or NULL. */
static bool listed(const char *path, const char *name, int *count)
{
    B2hFolder *folder;
    bool found = false;
    int all = 0;
    Error e;

    if (b2h_folder_open(path, &folder) != OK)
        return false;
    while ((e = b2h_folder_next(folder, &other)) == OK) {
        all++;
        if (name && strcmp(other.name, name) == 0) {
            item = other;
            found = true;
        }
    }
    b2h_folder_close(folder);
    if (count)
        *count = all;
    return e == ERROR_KEYS_END && (found || !name);
}

static void number_of(char name[9], int i)
{
    strcpy(name, "file-000");
    name[5] = (char)('0' + i / 100);
    name[6] = (char)('0' + i / 10 % 10);
    name[7] = (char)('0' + i % 10);
}

static void path_of(char *path, const char *name)
{
    strcat(strcpy(path, FOLDER "/"), name);
}

static int empty(void)
{
    B2hFolder *folder, *second;

    NEED(b2h_folder_create(FOLDER) == OK);
    NEED(b2h_folder_open(FOLDER, &folder) == OK);
    NEED(b2h_folder_next(folder, &item) == ERROR_KEYS_END && b2h_folder_next(folder, &item) == ERROR_KEYS_END);
    b2h_folder_close(folder);

    /* Removed while it is open, with what it had. */
    NEED(put(FOLDER "/one", "1") == OK && put(FOLDER "/two", "2") == OK);
    NEED(b2h_folder_open(FOLDER, &folder) == OK && b2h_folder_open(FOLDER, &second) == OK);
    NEED(b2h_folder_next(folder, &item) == OK && b2h_folder_next(second, &other) == OK);
    NEED(res2h_remove(FOLDER "/one") == OK && res2h_remove(FOLDER "/two") == OK && res2h_remove(FOLDER) == OK);
    /* The listing goes on with what the kernel had told it, and ends. */
    Error e = OK, f = OK;

    for (int i = 0; i < 2; i++) {
        e = b2h_folder_next(folder, &item);
        f = b2h_folder_next(second, &other);
    }
    NEED(e == ERROR_KEYS_END && f == ERROR_KEYS_END && b2h_folder_next(folder, &item) == ERROR_KEYS_END);
    NEED(open_error(FOLDER) == ERROR_FILE_NOT_FOUND);
    b2h_folder_close(folder);
    b2h_folder_close(second);
    b2h_folder_close(NULL);

    /* Something given, until it is taken. */
    char given[64];
    Stream *s;

    strcat(strcpy(given, b2h_process_shared()), "/given");
    NEED(put("/tmp/folders-given", "x") == OK);
    NEED(res2h_stream_open("/tmp/folders-given", OPEN_READ, &s, 0) == OK);
    NEED(res2h_give(HANDLE(s), given) == OK && res2h_stream_close(s) == OK);
    NEED(listed(b2h_process_shared(), "given", NULL) && item.type == B2H_GIVEN);
    NEED(info(given) == OK && item.type == B2H_GIVEN);
    NEED(res2h_stream_open(given, OPEN_READ, &s, 0) == OK && res2h_stream_close(s) == OK);
    NEED(res2h_remove("/tmp/folders-given") == OK);
    return 0;
}

static int names(void)
{
    static const char *odd[] = { "a~b", "~0~1", "with spaces", "ação ☕", "x" };
    char path[320], name[9];
    int count = 0;

    NEED(b2h_folder_create(FOLDER) == OK);
    for (int i = 0; i < MANY; i++) {
        number_of(name, i);
        path_of(path, name);
        NEED(put(path, "abc") == OK);
    }
    NEED(listed(FOLDER, "file-299", &count) && count == MANY && item.type == B2H_FILE && item.size == 3);

    for (size_t i = 0; i < sizeof odd / sizeof odd[0]; i++) {
        path_of(path, odd[i]);
        NEED(put(path, "ab") == OK && listed(FOLDER, odd[i], NULL) && item.size == 2);
        NEED(is(path, B2H_FILE, 2) && strcmp(item.name, odd[i]) == 0);
        NEED(res2h_remove(path) == OK);
    }
    memset(longest, 'n', 255);
    longest[255] = '\0';
    path_of(path, longest);
    NEED(put(path, "ab") == OK && listed(FOLDER, longest, NULL) && is(path, B2H_FILE, 2));
    NEED(strcmp(item.name, longest) == 0 && res2h_remove(path) == OK);

    /* Created and removed while two list it: each that stays comes once. */
    B2hFolder *folder, *second;
    static char seen[MANY], seen2[MANY];
    int turn = 0;

    NEED(b2h_folder_open(FOLDER, &folder) == OK && b2h_folder_open(FOLDER, &second) == OK);
    for (;;) {
        Error a = b2h_folder_next(folder, &item), b = b2h_folder_next(second, &other);

        NEED((a == OK || a == ERROR_KEYS_END) && (b == OK || b == ERROR_KEYS_END));
        if (a == ERROR_KEYS_END && b == ERROR_KEYS_END)
            break;
        if (a == OK && strncmp(item.name, "file-", 5) == 0)
            seen[atoi(item.name + 5)]++;
        if (b == OK && strncmp(other.name, "file-", 5) == 0)
            seen2[atoi(other.name + 5)]++;
        if (turn < 50) { /* the first 50 files go, and 50 come */
            number_of(name, turn);
            path_of(path, name);
            NEED(res2h_remove(path) == OK);
            path[strlen(path) - 8] = 'F';
            NEED(put(path, "new") == OK);
            turn++;
        }
    }
    b2h_folder_close(folder);
    b2h_folder_close(second);
    for (int i = 0; i < MANY; i++) {
        NEED(i < 50 ? seen[i] <= 1 && seen2[i] <= 1 : seen[i] == 1 && seen2[i] == 1);
        number_of(name, i);
        if (i < 50)
            name[0] = 'F';
        path_of(path, name);
        NEED(res2h_remove(path) == OK);
    }
    NEED(res2h_remove(FOLDER) == OK);
    return 0;
}

static Error set_date(const char *name, const char *date)
{
    Database *db;
    char key[32];
    Error e = res2h_db_open(FOLDER, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    strcat(strcpy(key, name), "/date");
    e = res2h_db_set_text(db, key, date);
    if (e != OK) {
        res2h_db_close(db);
        return e;
    }
    return res2h_db_close(db);
}

static int types_and_dates(void)
{
    static const struct {
        const char *text;
        int64_t us;
    } dates[] = {
        { "1970-01-01T00:00:00Z", 0 },
        { "1970-01-01T00:00:01.5Z", 1500000 },
        { "1970-01-02T00:00:00.25Z", 86400250000 },
        { "2000-02-29T12:00:00.125Z", 951825600125000 },
        { "2026-12-28T12:34:56.7891Z", 1798461296789100 },
        { "2026-12-28T12:34:56.78912Z", 1798461296789120 },
        { "2026-12-28T12:34:56.789012Z", 1798461296789012 },
        { "1969-07-20T20:17:40Z", -14182940000000 },
        { "1969-12-31T23:59:59.999999Z", -1 },
    };

    NEED(b2h_folder_create(FOLDER) == OK && put(FOLDER "/file", "content") == OK);
    NEED(b2h_folder_create(FOLDER "/sub") == OK && b2h_link_create(FOLDER "/link", "file") == OK);
    NEED(is(FOLDER "/file", B2H_FILE, 7) && !item.executable && !item.read_only && item.changed_us != 0);
    NEED(strcmp(item.name, "file") == 0);
    NEED(is(FOLDER "/sub", B2H_FOLDER, 0) && is(FOLDER "/link", B2H_LINK, 0) && is(FOLDER "/sub/", B2H_FOLDER, 0));
    NEED(is("/tmp", B2H_FOLDER, 0) && strcmp(item.name, "tmp") == 0);
    NEED(is("/", B2H_FOLDER, 0) && strcmp(item.name, "/") == 0);
    NEED(listed(FOLDER, "file", NULL) && item.type == B2H_FILE && item.size == 7 && item.changed_us != 0);
    NEED(listed(FOLDER, "sub", NULL) && item.type == B2H_FOLDER);
    NEED(listed(FOLDER, "link", NULL) && item.type == B2H_LINK);

    for (size_t i = 0; i < sizeof dates / sizeof dates[0]; i++) {
        NEED(set_date("file", dates[i].text) == OK);
        NEED(is(FOLDER "/file", B2H_FILE, 7) && item.changed_us == dates[i].us);
        NEED(listed(FOLDER, "file", NULL) && item.changed_us == dates[i].us);
    }

    /* The marks. */
    Database *db;

    NEED(res2h_db_open(FOLDER, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(res2h_db_set_bool(db, "file/executable", true) == OK && res2h_db_set_bool(db, "file/read_only", true) == OK);
    NEED(res2h_db_close(db) == OK);
    NEED(is(FOLDER "/file", B2H_FILE, 7) && item.executable && item.read_only);
    NEED(listed(FOLDER, "file", NULL) && item.executable && item.read_only);
    NEED(res2h_db_open(FOLDER, OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(res2h_db_set_bool(db, "file/read_only", false) == OK && res2h_db_close(db) == OK);

    NEED(info(FOLDER "/none") == ERROR_FILE_NOT_FOUND && info(FOLDER "/none/a") == ERROR_FILE_NOT_FOUND);
    NEED(info("tmp") == ERROR_FILE_BAD_NAME && info("") == ERROR_FILE_BAD_NAME);
    NEED(info(FOLDER "/file/a") == ERROR_FILE_NOT_FOLDER);

    /* What is in /shared. */
    int count = 0;

    NEED(res2h_create_stream("/shared/f-stream", NULL) == OK && res2h_create_database("/shared/f-db") == OK);
    NEED(res2h_create_block("/shared/f-block", 300) == OK);
    NEED(is("/shared/f-stream", B2H_STREAM, 0) && is("/shared/f-db", B2H_DATABASE, 0));
    NEED(is("/shared/f-block", B2H_BLOCK, 300));
    NEED(listed("/shared", "f-stream", NULL) && item.type == B2H_STREAM);
    NEED(listed("/shared", "f-db", NULL) && item.type == B2H_DATABASE);
    NEED(listed("/shared", "f-block", NULL) && item.type == B2H_BLOCK && item.size == 300);
    NEED(open_error("/shared/f-stream") == ERROR_FILE_NOT_FOLDER && open_error("/shared/f-db") == ERROR_FILE_NOT_FOLDER);
    NEED(open_error("/shared/f-block") == ERROR_FILE_NOT_FOLDER);
    NEED(res2h_remove("/shared/f-stream") == OK && res2h_remove("/shared/f-db") == OK);
    NEED(res2h_remove("/shared/f-block") == OK);

    /* In / and /dev all but the links say that they are folders. */
    NEED(listed("/", "tmp", &count) && count > 3 && item.type == B2H_FOLDER);
    NEED(listed("/dev", "null", NULL) && item.type == B2H_FOLDER);
    NEED(is("/dev/null", B2H_FOLDER, 0));

    /* What isn't a folder, and what can't be created. */
    NEED(put(FOLDER "/x.toml", "a = 1\n") == OK && put(FOLDER "/bad", "not [ a database") == OK);
    NEED(open_error(FOLDER "/file") == ERROR_FILE_NOT_FOLDER && open_error(FOLDER "/x.toml") == ERROR_FILE_NOT_FOLDER);
    NEED(open_error(FOLDER "/bad") == ERROR_FILE_NOT_FOLDER && open_error(FOLDER "/none") == ERROR_FILE_NOT_FOUND);

    NEED(b2h_folder_create(FOLDER "/sub") == ERROR_FILE_EXISTS && b2h_folder_create(FOLDER "/file") == ERROR_FILE_EXISTS);
    NEED(b2h_folder_create(FOLDER "/none/a") == ERROR_FILE_NOT_FOUND);
    NEED(b2h_folder_create(FOLDER "/file/a") == ERROR_FILE_NOT_FOLDER);
    NEED(b2h_folder_create("/") == ERROR_FILE_BAD_NAME && b2h_folder_create("tmp/a") == ERROR_FILE_BAD_NAME);
    NEED(is(FOLDER "/file", B2H_FILE, 7));

    const char *made[] = { FOLDER "/file", FOLDER "/x.toml", FOLDER "/bad", FOLDER "/link", FOLDER "/sub", FOLDER };

    for (size_t i = 0; i < sizeof made / sizeof made[0]; i++)
        NEED(res2h_remove(made[i]) == OK);
    return 0;
}

static bool leads(const char *path, const char *to)
{
    return b2h_link_target(path, target, sizeof target) == OK && strcmp(target, to) == 0;
}

static int links(void)
{
    char small[32] = "before";

    NEED(b2h_folder_create(FOLDER) == OK && put(FOLDER "/file", "content") == OK);
    NEED(b2h_folder_create(FOLDER "/sub") == OK);
    NEED(b2h_link_create(FOLDER "/to-file", FOLDER "/file") == OK && leads(FOLDER "/to-file", FOLDER "/file"));
    NEED(b2h_link_create(FOLDER "/to-folder", "sub") == OK && leads(FOLDER "/to-folder", "sub"));
    NEED(b2h_link_create(FOLDER "/nowhere", "/none/a") == OK && leads(FOLDER "/nowhere", "/none/a"));
    NEED(b2h_link_create(FOLDER "/chain", "to-folder") == OK && leads(FOLDER "/chain", "to-folder"));
    NEED(b2h_link_create(FOLDER "/sub/back", "../file") == OK && leads(FOLDER "/sub/back", "../file"));

    NEED(is(FOLDER "/to-file", B2H_LINK, 0) && is(FOLDER "/file", B2H_FILE, 7));
    NEED(listed(FOLDER "/chain", "back", NULL) && item.type == B2H_LINK); /* listing follows them */

    /* Just fits, and one byte less. */
    NEED(b2h_link_target(FOLDER "/to-folder", small, 3) == ERROR_BAD_REQUEST && strcmp(small, "before") == 0);
    NEED(b2h_link_target(FOLDER "/to-folder", small, 4) == OK && strcmp(small, "sub") == 0);

    NEED(b2h_link_target(FOLDER "/file", small, sizeof small) == ERROR_WRONG_TYPE);
    NEED(b2h_link_target(FOLDER "/sub", small, sizeof small) == ERROR_WRONG_TYPE);
    NEED(b2h_link_target("/", small, sizeof small) == ERROR_WRONG_TYPE);
    NEED(b2h_link_target(FOLDER "/none", small, sizeof small) == ERROR_FILE_NOT_FOUND);

    NEED(b2h_link_create(FOLDER "/file", "x") == ERROR_FILE_EXISTS);
    NEED(b2h_link_create(FOLDER "/new", "") == ERROR_BAD_REQUEST && b2h_link_create(FOLDER "/new", NULL) == ERROR_BAD_REQUEST);
    memset(longest, 'n', 1024);
    longest[1024] = '\0';
    NEED(b2h_link_create(FOLDER "/new", longest) == ERROR_BAD_REQUEST && info(FOLDER "/new") == ERROR_FILE_NOT_FOUND);

    longest[1023] = '\0';
    NEED(b2h_link_create(FOLDER "/long", longest) == OK && leads(FOLDER "/long", longest));
    NEED(listed(FOLDER, "long", NULL) && item.type == B2H_LINK);

    const char *made[] = { "sub/back", "sub", "file", "to-file", "to-folder", "nowhere", "chain", "long" };

    for (size_t i = 0; i < sizeof made / sizeof made[0]; i++) {
        char path[64] = FOLDER "/";

        NEED(res2h_remove(strcat(path, made[i])) == OK);
    }
    NEED(res2h_remove(FOLDER) == OK);
    return 0;
}

/* 100 files, for the time of listing them: made, listed 10 times, and removed. */
static int hundred(const char *what)
{
    char path[320], name[9];
    int count = 0;

    if (*what == 'm') {
        NEED(b2h_folder_create(FOLDER) == OK);
        for (int i = 0; i < 100; i++) {
            number_of(name, i);
            path_of(path, name);
            NEED(put(path, "abc") == OK);
        }
    } else if (*what == 'l') {
        for (int i = 0; i < 10; i++)
            NEED(listed(FOLDER, NULL, &count) && count == 100);
    } else if (*what == 'r') {
        for (int i = 0; i < 100; i++) {
            number_of(name, i);
            path_of(path, name);
            NEED(res2h_remove(path) == OK);
        }
        NEED(res2h_remove(FOLDER) == OK);
    }
    return 0;
}

int main(int count, char **args)
{
    if (count < 2)
        return -1;
    switch (args[1][0]) {
    case 'e': return empty();
    case 'n': return names();
    case 't': return types_and_dates();
    case 'l': return links();
    case 'h': return hundred(args[2]);
    }
    return -1;
}
