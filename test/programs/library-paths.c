/* What res2h does by path, and what it creates: test/kernel/library-paths.c. The first argument is a letter that says
 * which, and the third, of some, a program's number. Returns 0, or the line of the first thing that wasn't as it
 * should, which it also logs. */
#include <stdlib.h>
#include <string.h>

#include "program.h"
#include "res2h/res2h.h"

#define BIG (1024 * 1024)
#define FOLDER "/tmp/paths"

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

/* ---- Making what is tried ---- */

static Error put(const char *path, const char *text)
{
    Block *b;
    Error e = res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &b);

    if (e != OK)
        return e;
    e = res2h_block_write(b, 0, text, strlen(text), NULL);
    Error closed = res2h_block_close(b);
    return e != OK ? e : closed;
}

static bool holds(const char *path, const char *text)
{
    Block *b;
    char found[64] = "";
    size_t got = 0;

    if (res2h_block_open(path, OPEN_READ, &b) != OK)
        return false;
    res2h_block_read(b, 0, found, sizeof found - 1, &got);
    res2h_block_close(b);
    return got == strlen(text) && memcmp(found, text, got) == 0;
}

/* A folder, or with `to` a link, as the name in the folder. */
static Error make(const char *folder, const char *name, const char *to)
{
    Database *db;
    char key[64];
    Error e = res2h_db_open(folder, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    res2h_db_set_empty(db, name, DB_OBJECT);
    strcat(strcpy(key, name), "/type");
    res2h_db_set_text(db, key, to ? "link" : "folder");
    if (to) {
        strcat(strcpy(key, name), "/to");
        res2h_db_set_text(db, key, to);
    }
    return res2h_db_close(db);
}

static bool is(const char *path, Res2hType type, uint64_t size)
{
    Res2hInfo info = { 0 };

    return res2h_info_at(path, &info) == OK && info.type == type && info.size == size && res2h_exists(path);
}

static bool gives(const char *path, Error error)
{
    Res2hInfo info = { 0 };

    return res2h_info_at(path, &info) == error && !res2h_exists(path);
}

/* ---- Names ---- */

static int names(void)
{
    char path[32], longest[sizeof FOLDER + 258] = FOLDER "/";
    Res2hInfo info = { .path = path, .path_size = sizeof path };

    NEED(make("/tmp", "paths", NULL) == OK);
    NEED(put(FOLDER "/a~b", "tilde") == OK && is(FOLDER "/a~b", RES2H_BLOCK, 5));
    NEED(is(FOLDER "/a~b/", RES2H_BLOCK, 5) && is("//tmp/./paths/x/../a~b", RES2H_BLOCK, 5));
    NEED(res2h_remove(FOLDER "/a~b/") == OK && !res2h_exists(FOLDER "/a~b"));
    NEED(res2h_remove(FOLDER "/a~b") == ERROR_FILE_NOT_FOUND && gives(FOLDER "/a~b", ERROR_FILE_NOT_FOUND));

    memset(longest + sizeof FOLDER, 'n', 255);
    NEED(put(longest, "long") == OK && is(longest, RES2H_BLOCK, 4) && res2h_remove(longest) == OK);

    NEED(gives("", ERROR_FILE_BAD_NAME) && gives("tmp", ERROR_FILE_BAD_NAME));
    NEED(res2h_remove("") == ERROR_FILE_BAD_NAME && res2h_remove("/") == ERROR_FILE_BAD_NAME);
    NEED(res2h_remove("tmp/paths") == ERROR_FILE_BAD_NAME);
    NEED(is("/", RES2H_DATABASE, 0) && is("/tmp", RES2H_DATABASE, 0) && is(FOLDER, RES2H_DATABASE, 0));

    /* The path that was asked for, if it fits. */
    NEED(res2h_info_at("/tmp/paths/", &info) == OK && strcmp(path, "/tmp/paths/") == 0 && info.path_size == 12);
    info = (Res2hInfo){ .path = path, .path_size = 4 };
    NEED(res2h_info_at(FOLDER, &info) == ERROR_BAD_REQUEST && info.path_size == 11);
    NEED(info.type == RES2H_DATABASE);

    /* A missing folder, and a file in the middle, also one that reads as a database: nothing in it is touched. */
    NEED(gives(FOLDER "/none/a", ERROR_FILE_NOT_FOUND) && res2h_remove(FOLDER "/none/a") == ERROR_FILE_NOT_FOUND);
    NEED(put(FOLDER "/file.toml", "key = 1\n") == OK);
    NEED(gives(FOLDER "/file.toml/key", ERROR_FILE_NOT_FOLDER));
    NEED(res2h_remove(FOLDER "/file.toml/key") == ERROR_FILE_NOT_FOLDER);
    NEED(holds(FOLDER "/file.toml", "key = 1\n"));
    NEED(put(FOLDER "/text", "not [ a database") == OK);
    NEED(gives(FOLDER "/text/a", ERROR_FILE_NOT_FOLDER) && res2h_remove(FOLDER "/text/a") == ERROR_FILE_NOT_FOLDER);
    NEED(gives(FOLDER "/text/a/b", ERROR_FILE_NOT_FOLDER));

    NEED(res2h_remove(FOLDER) == ERROR_FILE_NOT_EMPTY);
    NEED(res2h_remove(FOLDER "/text") == OK && res2h_remove(FOLDER "/file.toml") == OK);
    NEED(res2h_remove(FOLDER) == OK && !res2h_exists(FOLDER));
    return 0;
}

/* ---- Moving and copying ---- */

static int move_copy(void)
{
    NEED(make("/tmp", "paths", NULL) == OK && make(FOLDER, "sub", NULL) == OK);
    NEED(put(FOLDER "/one", "first") == OK && put(FOLDER "/two", "second") == OK);

    NEED(res2h_copy(FOLDER "/one", FOLDER "/sub/one", false) == OK && holds(FOLDER "/sub/one", "first"));
    NEED(res2h_copy(FOLDER "/two", FOLDER "/sub/one", false) == ERROR_FILE_EXISTS);
    NEED(res2h_copy(FOLDER "/two", FOLDER "/sub/one", true) == OK && holds(FOLDER "/sub/one", "second"));
    NEED(res2h_copy(FOLDER "/none", FOLDER "/three", false) == ERROR_FILE_NOT_FOUND);

    NEED(res2h_move(FOLDER "/one", FOLDER "/two", false) == ERROR_FILE_EXISTS);
    NEED(res2h_move(FOLDER "/one", FOLDER "/two", true) == OK && holds(FOLDER "/two", "first"));
    NEED(!res2h_exists(FOLDER "/one"));
    NEED(res2h_move(FOLDER "/two", FOLDER "/sub/three", false) == OK && holds(FOLDER "/sub/three", "first"));
    NEED(res2h_copy(FOLDER "/sub", FOLDER "/other", false) == OK && holds(FOLDER "/other/three", "first"));

    NEED(res2h_remove(FOLDER "/sub/one") == OK && res2h_remove(FOLDER "/sub/three") == OK);
    NEED(res2h_remove(FOLDER "/sub") == OK && res2h_remove(FOLDER "/other/one") == OK);
    NEED(res2h_remove(FOLDER "/other/three") == OK && res2h_remove(FOLDER "/other") == OK);
    NEED(res2h_remove(FOLDER) == OK);
    return 0;
}

/* ---- Links ---- */

static int links(void)
{
    char name[] = "l0", to[] = "l0";

    NEED(make("/tmp", "paths", NULL) == OK && put(FOLDER "/file", "content") == OK);
    NEED(make(FOLDER, "link", FOLDER "/file") == OK);
    NEED(is(FOLDER "/link", RES2H_BLOCK, 7));
    NEED(res2h_copy(FOLDER "/link", FOLDER "/copy", false) == OK && holds(FOLDER "/copy", "content"));
    NEED(res2h_move(FOLDER "/link", FOLDER "/moved", false) == OK && !res2h_exists(FOLDER "/link"));
    NEED(is(FOLDER "/moved", RES2H_BLOCK, 7));
    NEED(res2h_remove(FOLDER "/moved") == OK && holds(FOLDER "/file", "content"));

    NEED(make(FOLDER, "nowhere", FOLDER "/none") == OK && gives(FOLDER "/nowhere", ERROR_FILE_NOT_FOUND));
    NEED(res2h_remove(FOLDER "/nowhere") == OK);
    NEED(make(FOLDER, "root", "/") == OK && is(FOLDER "/root", RES2H_DATABASE, 0));

    /* Short ones, from the link's folder: also when that folder is reached through another link. */
    NEED(make(FOLDER, "sub", NULL) == OK && make(FOLDER "/sub", "deeper", NULL) == OK);
    NEED(put(FOLDER "/sub/target", "here") == OK);
    NEED(make(FOLDER, "short", "file") == OK && is(FOLDER "/short", RES2H_BLOCK, 7));
    NEED(make(FOLDER "/sub", "back", "../file") == OK && is(FOLDER "/sub/back", RES2H_BLOCK, 7));
    NEED(make(FOLDER, "dir", "sub/deeper") == OK && is(FOLDER "/dir", RES2H_DATABASE, 0));
    NEED(make(FOLDER "/sub/deeper", "up", "../target") == OK && is(FOLDER "/dir/up", RES2H_BLOCK, 4));
    NEED(holds(FOLDER "/dir/up", "here")); /* as the kernel goes */

    /* 8 in a row, then 9. */
    NEED(make(FOLDER, "l1", "file") == OK);
    for (int i = 2; i <= 9; i++) {
        name[1] = (char)('0' + i);
        to[1] = (char)('0' + i - 1);
        NEED(make(FOLDER, name, to) == OK);
    }
    NEED(is(FOLDER "/l8", RES2H_BLOCK, 7) && gives(FOLDER "/l9", ERROR_FILE_TOO_MANY_LINKS));
    NEED(make(FOLDER, "round", "about") == OK && make(FOLDER, "about", "round") == OK);
    NEED(gives(FOLDER "/round", ERROR_FILE_TOO_MANY_LINKS));

    const char *made[] = { "sub/deeper/up", "sub/deeper", "sub/target", "sub/back", "sub", "dir", "short", "root",
                           "round", "about", "copy", "file", "l1", "l2", "l3", "l4", "l5", "l6", "l7", "l8", "l9" };

    for (size_t i = 0; i < sizeof made / sizeof made[0]; i++) {
        char path[64] = FOLDER "/";

        NEED(res2h_remove(strcat(path, made[i])) == OK);
    }
    NEED(res2h_remove(FOLDER) == OK);
    return 0;
}

/* ---- Creating ---- */

static Error say_in(Stream *s, const char *text)
{
    return res2h_stream_write(s, text, strlen(text), NULL, 0);
}

static bool hears(Stream *s, const char *text)
{
    char found[32] = "";
    size_t got = 0;

    return res2h_stream_read(s, found, sizeof found - 1, &got, 0) == OK && got == strlen(text) &&
           memcmp(found, text, got) == 0;
}

static Error silence(Stream *s)
{
    char found[32];

    return res2h_stream_read(s, found, sizeof found, NULL, 0);
}

static int streams(void)
{
    const char *path = "/shared/paths-stream";
    Stream *w, *a, *b;

    /* All zeros: bytes, each to one reader, and it goes on without a writer. */
    NEED(res2h_create_stream(path, NULL) == OK && is(path, RES2H_STREAM, 0));
    NEED(res2h_create_stream(path, NULL) == ERROR_FILE_EXISTS && res2h_create_database(path) == ERROR_FILE_EXISTS);
    NEED(res2h_stream_open(path, OPEN_READ, &a, 0) == OK && res2h_stream_open(path, OPEN_READ, &b, 0) == OK);
    NEED(res2h_stream_open(path, OPEN_WRITE, &w, 0) == OK && say_in(w, "one") == OK);
    NEED(hears(a, "one") && silence(b) == ERROR_TIME_LIMIT);
    NEED(res2h_stream_close(w) == OK && silence(a) == ERROR_TIME_LIMIT);
    NEED(res2h_stream_close(a) == OK && res2h_stream_close(b) == OK && res2h_remove(path) == OK);
    NEED(!res2h_exists(path));

    const StreamOptions everyone = { .to_everyone = true, .message = 8 };

    NEED(res2h_create_stream(path, &everyone) == OK);
    NEED(res2h_stream_open(path, OPEN_READ, &a, 0) == OK && res2h_stream_open(path, OPEN_READ, &b, 0) == OK);
    NEED(res2h_stream_open(path, OPEN_WRITE, &w, 0) == OK);
    NEED(say_in(w, "123456789") != OK && say_in(w, "to all") == OK);
    NEED(hears(a, "to all") && hears(b, "to all"));
    NEED(res2h_stream_close(w) == OK && res2h_stream_close(a) == OK && res2h_stream_close(b) == OK);
    NEED(res2h_remove(path) == OK);

    const StreamOptions piped = { .pipe = true };

    NEED(res2h_create_stream(path, &piped) == OK);
    NEED(res2h_stream_open(path, OPEN_READ, &a, 0) == OK && res2h_stream_open(path, OPEN_WRITE, &w, 0) == OK);
    NEED(say_in(w, "last") == OK && res2h_stream_close(w) == OK);
    NEED(hears(a, "last") && silence(a) == ERROR_STREAM_END);
    NEED(res2h_stream_close(a) == OK && res2h_remove(path) == OK);

    const StreamOptions kept = { .to_everyone = true, .keep = true, .message = 8, .queue = 64 };

    NEED(res2h_create_stream(path, &kept) == OK);
    NEED(res2h_stream_open(path, OPEN_WRITE, &w, 0) == OK && say_in(w, "before") == OK);
    NEED(res2h_stream_open(path, OPEN_READ, &a, 0) == OK && hears(a, "before"));
    NEED(res2h_stream_close(w) == OK && res2h_stream_close(a) == OK && res2h_remove(path) == OK);

    const StreamOptions small = { .queue = 4 };

    NEED(res2h_create_stream(path, &small) == OK);
    NEED(res2h_stream_open(path, OPEN_WRITE, &w, 0) == OK && say_in(w, "full") == OK);
    NEED(say_in(w, "x") == ERROR_TIME_LIMIT);
    NEED(res2h_stream_close(w) == OK && res2h_remove(path) == OK);

    /* Nothing is left of one that can't be. */
    const StreamOptions large = { .queue = 2 * BIG };

    NEED(res2h_create_stream(path, &large) == ERROR_BAD_REQUEST && !res2h_exists(path));
    return 0;
}

/* Where one is created: /shared, or a program's own `shared`. */
static int create_in(const char *folder)
{
    char path[64];
    Block *block;
    Database *db;
    uint64_t size = 99;
    int64_t value = 0;

    strcat(strcpy(path, folder), "/paths-block");
    NEED(res2h_create_block(path, 0) == OK && is(path, RES2H_BLOCK, 0));
    NEED(res2h_block_open(path, OPEN_WRITE, &block) == OK && res2h_block_size(block, &size) == OK && size == 0);
    NEED(res2h_lock(HANDLE(block), 0, NULL) == OK && res2h_unlock(HANDLE(block)) == OK);
    NEED(res2h_block_close(block) == OK && res2h_remove(path) == OK);
    NEED(res2h_create_block(path, 300) == OK && is(path, RES2H_BLOCK, 300) && res2h_remove(path) == OK);

    strcat(strcpy(path, folder), "/paths~db");
    NEED(res2h_create_database(path) == OK && is(path, RES2H_DATABASE, 0));
    NEED(res2h_db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && res2h_db_set_int(db, "n", 5) == OK);
    NEED(res2h_db_close(db) == OK);
    NEED(res2h_create_database(path) == ERROR_FILE_EXISTS && res2h_create_block(path, 1) == ERROR_FILE_EXISTS);
    NEED(res2h_db_open(path, OPEN_READ, &db, NULL, 0) == OK && res2h_db_get_int(db, "n", &value) == OK);
    NEED(value == 5 && res2h_db_close(db) == OK && res2h_remove(path) == OK && !res2h_exists(path));
    return 0;
}

/* "/proc/12/shared", of this program. */
static const char *own_shared(void)
{
    static char path[32] = "/proc/";
    char digits[12];
    size_t count = 0, size = strlen(path);

    for (int rest = process_own()->number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    while (count)
        path[size++] = digits[--count];
    strcpy(path + size, "/shared");
    return path;
}

static int create(void)
{
    int result = streams();

    if (result == 0)
        result = create_in("/shared");
    if (result == 0)
        result = create_in(own_shared());
    if (result != 0)
        return result;

    /* A folder of files. */
    NEED(res2h_create_database("/tmp/paths-db") == ERROR_NOT_SUPPORTED && !res2h_exists("/tmp/paths-db"));
    NEED(res2h_create_block("/tmp/paths-block", 1) == ERROR_NOT_SUPPORTED);
    NEED(res2h_create_stream("/tmp/paths-stream", NULL) == ERROR_NOT_SUPPORTED);
    NEED(res2h_create_database("/none/db") == ERROR_FILE_NOT_FOUND);
    NEED(res2h_create_database("/") == ERROR_FILE_BAD_NAME);
    return 0;
}

/* ---- A copy that is cancelled ---- */

/* Copies until one of the copies is cancelled. */
static int copying(void)
{
    Block *b;
    Error e = OK;

    NEED(res2h_block_open("/tmp/big", OPEN_WRITE | OPEN_CREATE, &b) == OK);
    NEED(res2h_block_resize(b, BIG) == OK && res2h_block_close(b) == OK);
    LOG("waiting");
    for (int i = 0; i < 10000 && e == OK; i++)
        e = res2h_copy("/tmp/big", "/tmp/big-copy", true);
    NEED(e == ERROR_CANCELLED);
    res2h_remove("/tmp/big-copy"); /* there if a copy ended before */
    NEED(res2h_remove("/tmp/big") == OK);
    return 0;
}

/* Of program `number`: removes its job, once there is one. */
static int cancel(const char *number)
{
    char program[32] = "/proc/", job[48];

    strcat(program, number);
    strcat(strcpy(job, program), "/jobs/1");
    while (res2h_remove(job) != OK) {
        NEED(res2h_exists(program));
        sleep_ms(1);
    }
    return 0;
}

static int end_other(const char *number)
{
    char program[32] = "/proc/";

    NEED(res2h_remove(strcat(program, number)) == OK);
    return 0;
}

int main(int count, const char *const *args)
{
    if (count < 2)
        return 1;
    switch (args[1][0]) {
    case 'n': return names();
    case 'm': return move_copy();
    case 'l': return links();
    case 'c': return create();
    case 'C': return copying();
    case 'x': return count > 2 ? cancel(args[2]) : 1;
    case 'k': return count > 2 ? end_other(args[2]) : 1;
    case 'w': LOG("waiting"); sleep_ms(60000); return 0;
    default: return 1;
    }
}
