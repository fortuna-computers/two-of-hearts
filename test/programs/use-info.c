/* Asks what is open, and gets blocks of streams, in the way that the letter of the second argument says, with
 * the path of the third. Returns 0, or the line of the first thing that wasn't as it should, which it also
 * logs: the test can't see the result of a program that another started. */
#include "resources.h"

#define BAD ((void *)8)
#define SIZE 26 /* of the file, which has the alphabet */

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

static size_t length_of(const char *text)
{
    size_t length = 0;

    while (text[length])
        length++;
    return length;
}

static bool same(const char *a, const char *b, size_t size)
{
    while (size > 0 && *a++ == *b++)
        size--;
    return size == 0;
}

/* Fills in info, and the path is this one. */
static bool path_is(Handle *handle, const char *path, ResourceInfo *info)
{
    static char text[64];

    *info = (ResourceInfo){ .path = text, .path_size = sizeof text };
    return res_info(handle, info) == OK && info->path == text && info->path_size == length_of(path) + 1 &&
           same(text, path, info->path_size);
}

/* The path: a file with the alphabet, in /tmp. */
static int one_file(const char *path)
{
    ResourceInfo info, again;
    Stream *s;
    Block *b, *own;
    Database *db;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK && block_open(path, OPEN_READ, &own) == OK);
    NEED(path_is(HANDLE(s), path, &info) && info.type == RESOURCE_FILE && info.size == SIZE);
    NEED(info.changed != 0 && !info.executable && !info.read_only && info.id != 0 && info.device != 0);
    NEED(path_is(HANDLE(own), path, &again) && again.id == info.id && again.device == info.device);

    /* The marks, which don't stop who has it open. */
    NEED(db_open("/tmp", OPEN_WRITE, &db, NULL, 0) == OK);
    NEED(db_set_bool(db, "letters/executable", true) == OK);
    NEED(db_set_bool(db, "letters/read_only", true) == OK && res_flush(HANDLE(db), NULL) == OK);
    NEED(path_is(HANDLE(own), path, &again) && again.executable && again.read_only);
    NEED(db_set_bool(db, "letters/executable", false) == OK);
    NEED(db_set_bool(db, "letters/read_only", false) == OK && res_flush(HANDLE(db), NULL) == OK);

    /* What a block of the stream does is the file's, also after a rename. */
    NEED(block_from_stream(s, &b) == OK && b && b != own);
    NEED(db_move(db, "letters", db, "renamed", false) == OK && res_flush(HANDLE(db), NULL) == OK);
    NEED(block_resize(b, 5) == OK && path_is(HANDLE(b), path, &info) && info.size == 5);
    NEED(path_is(HANDLE(s), path, &info) && info.size == 5 && info.type == RESOURCE_FILE);
    NEED(stream_close(s) == OK && path_is(HANDLE(b), path, &info));
    NEED(block_close(b) == OK && res_info(HANDLE(b), &info) == ERROR_BAD_REQUEST);

    /* Through a link, which isn't followed in the path. */
    NEED(db_set_empty(db, "link", DB_OBJECT) == OK && db_set_text(db, "link/type", "link") == OK);
    NEED(db_set_text(db, "link/to", "/tmp/renamed") == OK && res_flush(HANDLE(db), NULL) == OK);
    NEED(stream_open("/tmp/link", OPEN_READ, &s, 0) == OK && block_from_stream(s, &b) == OK);
    NEED(path_is(HANDLE(s), "/tmp/link", &info) && info.type == RESOURCE_FILE && info.size == 5);
    NEED(path_is(HANDLE(b), "/tmp/link", &info));
    NEED(block_write(b, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY); /* as the stream */
    NEED(db_remove(db, "link") == OK && db_remove(db, "renamed") == OK && db_close(db) == OK);
    NEED(path_is(HANDLE(b), "/tmp/link", &info) && info.id == 0 && info.size == 5);
    return 0;
}

/* How much the path needs. */
static int path_sizes(const char *path)
{
    size_t needed = length_of(path) + 1;
    char text[64];
    ResourceInfo info = { .path = text, .path_size = needed };
    Stream *s;

    NEED(stream_open(path, OPEN_READ, &s, 0) == OK);
    text[needed] = '#';
    NEED(res_info(HANDLE(s), &info) == OK && info.path_size == needed);
    NEED(same(text, path, needed) && text[needed] == '#');

    text[0] = '#';
    info = (ResourceInfo){ .path = text, .path_size = needed - 1 };
    NEED(res_info(HANDLE(s), &info) == ERROR_BAD_REQUEST && info.path_size == needed && text[0] == '#');
    NEED(info.path == text && info.type == RESOURCE_FILE && info.size == SIZE && info.id != 0);

    info = (ResourceInfo){ .path = text };
    NEED(res_info(HANDLE(s), &info) == ERROR_BAD_REQUEST && info.path_size == needed);
    info = (ResourceInfo){ .path = NULL };
    NEED(res_info(HANDLE(s), &info) == OK && !info.path && info.path_size == needed && info.size == SIZE);
    info = (ResourceInfo){ .path = NULL, .path_size = 7 };
    NEED(res_info(HANDLE(s), &info) == OK && info.path_size == needed);

    /* The gaps between the fields are written too. */
    union {
        ResourceInfo info;
        unsigned char bytes[sizeof(ResourceInfo)];
    } all;
    for (size_t i = 0; i < sizeof all; i++)
        all.bytes[i] = 0xa5;
    all.info.path = NULL;
    NEED(res_info(HANDLE(s), &all.info) == OK);
    for (size_t i = offsetof(ResourceInfo, read_only) + 1; i < offsetof(ResourceInfo, id); i++)
        NEED(all.bytes[i] == 0);
    for (size_t i = offsetof(ResourceInfo, type) + sizeof(ResourceType); i < offsetof(ResourceInfo, size); i++)
        NEED(all.bytes[i] == 0);
    return 0;
}

/* path: a TOML file. */
static int types(const char *path)
{
    ResourceInfo info;
    Database *db, *folder;
    Stream *s, *text, *changes;
    Block *b;
    Keys *keys;

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && path_is(HANDLE(db), path, &info));
    NEED(info.type == RESOURCE_FILE && info.size == 6 && info.id != 0);
    NEED(db_open("/tmp", OPEN_READ, &folder, NULL, 0) == OK && path_is(HANDLE(folder), "/tmp", &info));
    NEED(info.type == RESOURCE_FOLDER && info.device != 0);
    NEED(db_subscribe(db, "", &changes) == OK && path_is(HANDLE(changes), "", &info));
    NEED(info.type == RESOURCE_STREAM && info.id == 0 && info.device == 0 && info.changed == 0);
    NEED(block_from_stream(changes, &b) == ERROR_WRONG_TYPE && !b);
    NEED(block_open("/shared/block", OPEN_READ, &b) == OK && path_is(HANDLE(b), "/shared/block", &info));
    NEED(info.type == RESOURCE_BLOCK && info.size == 300);

    /* A stream to write has a text of its own while the file is open as a database. */
    NEED(stream_open(path, OPEN_READ, &s, 0) == OK && block_from_stream(s, &b) == OK);
    NEED(stream_open(path, OPEN_WRITE, &text, 0) == OK);
    b = BAD;
    NEED(block_from_stream(text, &b) == ERROR_FILE_OPEN && !b);
    NEED(path_is(HANDLE(text), path, &info) && info.type == RESOURCE_FILE && info.size == 6);

    NEED(db_keys_start(folder, "", &keys) == OK);
    info = (ResourceInfo){ .size = 9, .path = NULL };
    NEED(res_info((Handle *)keys, &info) == ERROR_WRONG_TYPE && info.size == 0 && info.path_size == 0);
    NEED(res_info((Handle *)77, &info) == ERROR_BAD_REQUEST && info.path_size == 0);
    NEED(res_info(NULL, &info) == ERROR_BAD_REQUEST);
    b = BAD;
    NEED(block_from_stream((Stream *)keys, &b) == ERROR_BAD_REQUEST && !b);
    NEED(block_from_stream((Stream *)db, &b) == ERROR_BAD_REQUEST);
    NEED(stream_close(s) == OK && block_from_stream(s, &b) == ERROR_BAD_REQUEST && !b);
    NEED(res_info(HANDLE(s), &info) == ERROR_BAD_REQUEST);
    return 0;
}

/* A stream whose device goes away. */
static int gone(const char *path)
{
    char text[64];
    ResourceInfo info = { .size = 9, .path = text, .path_size = sizeof text };
    Stream *s;

    NEED(stream_open(path, OPEN_READ, &s, 0) == OK);
    Wait wait = { HANDLE(s), WAIT_READ, false };
    LOG("waiting");
    NEED(res_wait(&wait, 1, FOREVER) == OK);
    NEED(res_info(HANDLE(s), &info) == ERROR_GONE && info.size == 0);
    NEED(info.path_size == length_of(path) + 1 && same(text, path, info.path_size));
    return 0;
}

/* ---- With what the parent gave ---- */

/* Starts this program again with "input" and this letter. */
static int start_child(Stream *input, const char *letter, const char *path, const char *more)
{
    const char *args[] = { "use-info", letter, path, more, NULL };
    int number;

    NEED(process_start(&(ProcessDescription){
                           .path = "/tmp/use-info.prog", .args = args,
                           .resources = &(InheritedResource){ "input", HANDLE(input) },
                           .resource_count = 1 },
                       &number) == OK);
    NEED(stream_close(input) == OK);
    return 0;
}

/* The shell. what: the letter of the child; then 'w' if it may write, 'r' if the file is removed first, 'g' if
 * a child of the child gets it. */
static int give(const char *path, const char *what)
{
    char letter[] = { what[0], '\0' };
    unsigned how = OPEN_READ;
    Stream *input;
    Database *db;

    if (what[0] && what[1] == 'w')
        how = OPEN_WRITE;
    NEED(stream_open(path, how, &input, 0) == OK);
    if (what[0] == 's')
        NEED(stream_move(input, 2, FROM_START, NULL) == OK);
    if (what[1] == 'r') {
        NEED(db_open("/tmp", OPEN_WRITE, &db, NULL, 0) == OK && db_remove(db, "letters") == OK);
        NEED(db_close(db) == OK);
    }
    return what[1] == 'g' ? start_child(input, "h", path, letter) : start_child(input, letter, path, what + 1);
}

static int give_again(const char *path, const char *letter)
{
    Stream *input;

    NEED(get_inherited_stream("input", &input) == OK);
    return start_child(input, letter, path, "");
}

/* Reads the file from its end to its start, and then the stream, which the parent left at 2. */
static int sort(const char *path, bool removed)
{
    Stream *input;
    Block *b;
    ResourceInfo info;
    char byte, text[SIZE];
    size_t got;

    NEED(get_inherited_stream("input", &input) == OK && path_is(HANDLE(input), path, &info));
    NEED(info.type == RESOURCE_FILE && info.size == SIZE && (info.id == 0) == removed);
    NEED(block_from_stream(input, &b) == OK && path_is(HANDLE(b), path, &info) && info.size == SIZE);
    for (int i = SIZE - 1; i >= 0; i--)
        NEED(block_read(b, (uint64_t)i, &byte, 1, NULL) == OK && byte == 'a' + i);
    NEED(block_write(b, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    NEED(stream_read(input, text, sizeof text, &got, 0) == OK && got == SIZE - 2 && text[0] == 'c');
    LOG("child done");
    return 0;
}

/* Cuts its output, also after the stream is closed. */
static int cut(const char *path)
{
    Stream *output;
    Block *b;
    ResourceInfo info;

    NEED(get_inherited_stream("input", &output) == OK && block_from_stream(output, &b) == OK);
    NEED(block_resize(b, 4) == OK && path_is(HANDLE(output), path, &info) && info.size == 4);
    NEED(stream_close(output) == OK && block_resize(b, 3) == OK && block_close(b) == OK);
    LOG("child done");
    return 0;
}

static int map(bool write)
{
    Stream *input;
    Block *b;
    void *memory;

    NEED(get_inherited_stream("input", &input) == OK && block_from_stream(input, &b) == OK);
    NEED(stream_close(input) == OK && block_map(b, &memory) == OK && same(memory, "abc", 3));
    if (write)
        *(volatile char *)memory = 'X';
    NEED(block_close(b) == OK);
    LOG("child done");
    return 0;
}

static int look_at_pipe(const char *path)
{
    Stream *input;
    Block *b = BAD;
    ResourceInfo info;

    NEED(get_inherited_stream("input", &input) == OK && path_is(HANDLE(input), path, &info));
    NEED(info.type == RESOURCE_STREAM && info.id == 0 && block_from_stream(input, &b) == ERROR_WRONG_TYPE && !b);
    LOG("child done");
    return 0;
}

/* ---- */

/* Ends with blocks and streams open, and one mapped. */
static int leave_open(const char *path)
{
    Stream *s;
    Block *b;
    void *memory;

    for (int i = 0; i < 10; i++)
        NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK && block_from_stream(s, &b) == OK);
    NEED(block_map(b, &memory) == OK);
    return 0;
}

static int crash(const char *path, char which)
{
    static const ResourceInfo constant;
    ResourceInfo info = { .path = NULL };
    Stream *s;

    NEED(stream_open(path, OPEN_READ, &s, 0) == OK);
    switch (which) {
    case 'i': res_info(HANDLE(s), BAD); break;
    case 'c': res_info(HANDLE(s), (ResourceInfo *)&constant); break;
    case 'p':
        info = (ResourceInfo){ .path = BAD, .path_size = 64 };
        res_info(HANDLE(s), &info);
        break;
    case 'b': block_from_stream(s, BAD); break;
    }
    return __LINE__; /* it is still there */
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    const char *path = argv[2], *more = argv[3];
    switch (argv[1][0]) {
    case 'f': return one_file(path);
    case 'n': return path_sizes(path);
    case 't': return types(path);
    case 'w': return gone(path);
    case 'g': return give(path, more);
    case 'h': return give_again(path, more);
    case 's': return sort(path, more[0] == 'r');
    case 'o': return cut(path);
    case 'm': return map(more[0] == 'w');
    case 'p': return look_at_pipe(path);
    case 'l': return leave_open(path);
    case 'c': return crash(path, more[0]);
    }
    return -1;
}
