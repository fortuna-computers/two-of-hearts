/* What is open, described without its path, and a block of a file that is open as a stream: in /tmp, /rom and
 * cards in memory, and of what isn't a file. */
#include "database-values.h"

#include "block.h"
#include "fs.h"
#include "log.h"
#include "many-ids.h"
#include "memory-block.h"
#include "memory-cards.h"
#include "memory-stream.h"
#include "ramdisk.h"
#include "resolver/folder.h"
#include "rom.h"
#include "stream.h"

#define STACK 16384

static const char *folder; /* where the files of a test are: "/tmp" or "/sd" */

/* ---- /dev/fake: a database, a pipe, a block and a stream ---- */

static Values values = VALUES;
static Resource *pipe_resource, *the_block;

static Error read_nothing(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                          char *sender)
{
    (void)resource, (void)position, (void)to, (void)size, (void)got, (void)sender;
    return ERROR_NOTHING_NOW;
}

static Error open_fake(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource stream = { .type = RESOURCE_STREAM, .read = read_nothing };

    (void)instance;
    (void)how;
    if (strcmp(inside, "values") == 0) {
        *resource = &values.resource;
    } else if (strcmp(inside, "pipe") == 0) {
        memory_stream_use(pipe_resource);
        *resource = pipe_resource;
    } else if (strcmp(inside, "block") == 0) {
        memory_block_use(the_block);
        *resource = the_block;
    } else if (strcmp(inside, "stream") == 0) {
        *resource = &stream;
    } else {
        return ERROR_FILE_NOT_FOUND;
    }
    return OK;
}

/* ---- Help ---- */

/* Each call has its own, up to four. Only for the thread of the test. */
static const char *path_of(const char *name)
{
    static char paths[4][64];
    static int last;

    last = (last + 1) % 4;
    snprintf(paths[last], sizeof paths[last], "%s%s%s", folder, *name ? "/" : "", name);
    return paths[last];
}

static Stream *open_stream(const char *path, unsigned how)
{
    Stream *stream;

    CHECK(stream_open(path, how, &stream, 0) == OK);
    if (!stream)
        test_end();
    return stream;
}

static Block *open_block(const char *path, unsigned how)
{
    Block *block;

    CHECK(block_open(path, how, &block) == OK);
    if (!block)
        test_end();
    return block;
}

static Block *block_of(Stream *stream)
{
    Block *block;

    CHECK(block_from_stream(stream, &block) == OK);
    if (!block)
        test_end();
    return block;
}

static void put(const char *name, const char *text)
{
    Stream *stream = open_stream(path_of(name), OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY);

    CHECK(stream_write(stream, text, strlen(text), NULL, 0) == OK && stream_close(stream) == OK);
}

static void make(const char *name, const char *type, const char *to)
{
    Database *db = open_db(folder, OPEN_WRITE);
    char key[64];

    CHECK(db_set_empty(db, name, DB_OBJECT) == OK);
    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_text(db, key, type) == OK);
    snprintf(key, sizeof key, "%s/to", name);
    CHECK(!to || db_set_text(db, key, to) == OK);
    CHECK(db_close(db) == OK);
}

static void move(const char *from, const char *name, const char *to, const char *new_name)
{
    Database *db = open_db(path_of(from), OPEN_WRITE), *other = open_db(path_of(to), OPEN_WRITE);

    CHECK(db_move(db, name, other, new_name, true) == OK && db_close(db) == OK && db_close(other) == OK);
}

static void remove_name(const char *name)
{
    Database *db = open_db(folder, OPEN_WRITE);

    CHECK(db_remove(db, name) == OK && db_close(db) == OK);
}

static bool same(const Details *a, const Details *b)
{
    return a->type == b->type && a->size == b->size && a->changed == b->changed &&
           a->executable == b->executable && a->read_only == b->read_only && a->id == b->id &&
           a->device == b->device;
}

static bool is_same_file(const Details *a, const Details *b)
{
    return a->id == b->id && a->device == b->device && a->id != 0 && a->device != 0;
}

static bool is_bare(const Details *details, ResourceType type, uint64_t size)
{
    return same(details, &(Details){ .type = type, .size = size });
}

/* What the folder's entry says. */
static Details entry(const char *in, const char *name)
{
    Database *db = open_db(in, OPEN_READ);
    Details details = { 0 };
    char key[64], text[DATE_SIZE];
    int64_t number;

    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_get_text(db, key, text, sizeof text, NULL) == OK);
    details.type = strcmp(text, "folder") == 0 ? RESOURCE_FOLDER : RESOURCE_FILE;
    snprintf(key, sizeof key, "%s/date", name);
    CHECK(db_get_text(db, key, text, sizeof text, NULL) == OK);
    CHECK(folder_date_from_text(text, &details.changed));
    snprintf(key, sizeof key, "%s/read_only", name);
    CHECK(db_get_bool(db, key, &details.read_only) == OK);
    snprintf(key, sizeof key, "%s/id", name);
    CHECK(db_get_int(db, key, &number) == OK && number != 0);
    details.id = (uint64_t)number;
    snprintf(key, sizeof key, "%s/device", name);
    CHECK(db_get_int(db, key, &number) == OK && number > 0);
    details.device = (uint64_t)number;
    if (details.type == RESOURCE_FILE) {
        snprintf(key, sizeof key, "%s/size", name);
        CHECK(db_get_int(db, key, &number) == OK);
        details.size = (uint64_t)number;
        snprintf(key, sizeof key, "%s/executable", name);
        CHECK(db_get_bool(db, key, &details.executable) == OK);
    }
    CHECK(db_close(db) == OK);
    return details;
}

static Details info_of_db(const char *path)
{
    Database *db = open_db(path, OPEN_READ);
    Details details;

    CHECK(db_info(db, &details) == OK && db_close(db) == OK);
    return details;
}

static Details info_of_stream(const char *path)
{
    Stream *stream = open_stream(path, OPEN_READ);
    Details details;

    CHECK(stream_info(stream, &details) == OK && stream_close(stream) == OK);
    return details;
}

/* All that is in this block. */
static bool contains(Block *block, const char *text)
{
    char got[64];
    size_t count = 0;

    CHECK(block_read(block, 0, got, sizeof got, &count) == OK);
    return count == strlen(text) && memcmp(got, text, count) == 0;
}

static bool reads(Stream *stream, const char *text)
{
    char got[64];
    size_t count = 0;

    CHECK(stream_read(stream, got, strlen(text), &count, 0) == OK);
    return count == strlen(text) && memcmp(got, text, count) == 0;
}

/* ---- Files and folders ---- */

static void check_file(const char *in, const char *name, bool is_toml)
{
    char path[80];
    Details told = entry(in, name), details;

    snprintf(path, sizeof path, "%s/%s", in, name);
    details = info_of_stream(path);
    CHECK(same(&details, &told));
    Block *block = open_block(path, OPEN_READ);
    CHECK(block_info(block, &details) == OK && same(&details, &told) && block_close(block) == OK);
    if (is_toml) {
        details = info_of_db(path);
        CHECK(same(&details, &told));
    }
}

static void test_fields(void)
{
    put("a.toml", "a = 1\n");
    make("inside", "folder", NULL);
    Database *db = open_db(folder, OPEN_WRITE);
    CHECK(db_set_bool(db, "a.toml/executable", true) == OK);
    CHECK(db_set_bool(db, "a.toml/read_only", true) == OK);
    CHECK(db_set_text(db, "a.toml/date", "2024-02-28T12:34:56Z") == OK && db_close(db) == OK);
    check_file(folder, "a.toml", true);
    Details file = info_of_stream(path_of("a.toml"));
    CHECK(file.type == RESOURCE_FILE && file.size == 6 && file.executable && file.read_only);

    Details told = entry(folder, "inside"), inside = info_of_db(path_of("inside"));
    CHECK(same(&told, &inside) && inside.type == RESOURCE_FOLDER && inside.size == 0);
    Details main_folder = info_of_db(folder);
    CHECK(main_folder.type == RESOURCE_FOLDER && main_folder.id != 0);
    CHECK(main_folder.device == file.device && inside.device == file.device);
    CHECK(main_folder.id != file.id && inside.id != file.id && main_folder.id != inside.id);

    db = open_db(folder, OPEN_WRITE);
    CHECK(db_set_bool(db, "a.toml/read_only", false) == OK && db_close(db) == OK);
    remove_name("a.toml");
    remove_name("inside");
}

static void test_changes(void)
{
    Details before, now;

    put("one", "123");
    make("inside", "folder", NULL);
    Database *db = open_db(folder, OPEN_WRITE);
    CHECK(db_set_text(db, "one/date", "2024-02-28T12:34:56Z") == OK && db_close(db) == OK);
    Stream *stream = open_stream(path_of("one"), OPEN_WRITE | OPEN_END);
    Block *block = open_block(path_of("one"), OPEN_READ);
    CHECK(stream_info(stream, &before) == OK && before.size == 3);
    CHECK(stream_write(stream, "45", 2, NULL, 0) == OK);
    CHECK(stream_info(stream, &now) == OK && now.size == 5 && now.changed != before.changed);
    CHECK(is_same_file(&before, &now));
    Details told = entry(folder, "one");
    CHECK(same(&told, &now) && block_info(block, &now) == OK && same(&told, &now));

    /* Another name, another folder, and none. */
    move("", "one", "", "two");
    told = entry(folder, "two");
    CHECK(stream_info(stream, &now) == OK && same(&told, &now) && now.size == 5);
    move("", "two", "inside", "three");
    told = entry(path_of("inside"), "three");
    CHECK(stream_info(stream, &now) == OK && same(&told, &now) && now.size == 5);
    move("inside", "three", "", "four");
    remove_name("four");
    CHECK(stream_info(stream, &now) == OK && now.type == RESOURCE_FILE && now.size == 5);
    CHECK(now.id == 0 && now.device == before.device);
    CHECK(stream_write(stream, "6", 1, NULL, 0) == OK);
    CHECK(block_info(block, &now) == OK && now.size == 6 && now.id == 0);
    put("four", "another");
    CHECK(block_info(block, &now) == OK && now.size == 6 && now.id == 0);
    CHECK(stream_close(stream) == OK && block_close(block) == OK);

    /* One that is replaced. */
    put("new", "1");
    block = open_block(path_of("four"), OPEN_READ);
    move("", "new", "", "four");
    CHECK(block_info(block, &now) == OK && now.size == 7 && now.id == 0 && block_close(block) == OK);
    remove_name("four");

    /* A folder. */
    db = open_db(path_of("inside"), OPEN_READ);
    move("", "inside", "", "moved");
    told = entry(folder, "moved");
    CHECK(db_info(db, &now) == OK && same(&told, &now));
    remove_name("moved");
    CHECK(db_info(db, &now) == OK && db_close(db) == OK);
    CHECK(same(&now, &(Details){ .type = RESOURCE_FOLDER, .device = before.device }));
}

/* The list of one name has `id` and `device`, as by their keys. is: what they must be, or NULL. */
static void check_listed(Database *db, const char *name, const Details *is)
{
    static const char *const fields[] = { "id", "device" };
    char field[32], key[32], text[80];
    int64_t found[2] = { 0 }, by_key;
    DbValue value;
    Keys *keys;

    CHECK(db_keys_start(db, name, &keys) == OK);
    while (value = (DbValue){ .text = text, .text_size = sizeof text },
           db_keys_next(keys, field, sizeof field, &value) == OK)
        for (int i = 0; i < 2; i++)
            if (strcmp(field, fields[i]) == 0)
                found[i] = value.integer;
    db_keys_end(keys);
    for (int i = 0; i < 2; i++) {
        snprintf(key, sizeof key, "%s/%s", name, fields[i]);
        CHECK(found[i] != 0 && db_get_int(db, key, &by_key) == OK && by_key == found[i]);
    }
    CHECK(!is || ((uint64_t)found[0] == is->id && (uint64_t)found[1] == is->device));
}

static void test_identity(void)
{
    char to[64];

    put("One.txt", "1");
    put("two.txt", "2");
    make("inside", "folder", NULL);
    snprintf(to, sizeof to, "%s/One.txt", folder);
    make("link", "link", to);
    Details one = info_of_stream(path_of("One.txt")), two = info_of_stream(path_of("two.txt"));
    Details link = info_of_stream(path_of("link"));
    CHECK(is_same_file(&one, &link) && !is_same_file(&one, &two) && one.device == two.device);
    if (strcmp(folder, "/sd") == 0) {
        Details capitals = info_of_stream(path_of("ONE.TXT"));
        CHECK(is_same_file(&one, &capitals));
    }

    /* A link has its own. */
    Database *db = open_db(folder, OPEN_WRITE);
    int64_t id, device;
    CHECK(db_get_int(db, "link/id", &id) == OK && id != 0 && (uint64_t)id != one.id);
    CHECK(db_get_int(db, "link/device", &device) == OK && (uint64_t)device == one.device);

    /* They are in the list of one name. */
    check_listed(db, "One.txt", &one);
    check_listed(db, "inside", NULL);
    check_listed(db, "link", NULL);

    /* They are not in what is entered from the list of a folder. */
    Keys *names, *fields;
    char name[24], field[32], text[80];
    DbValue value;
    int count = 0;
    CHECK(db_keys_start(db, "", &names) == OK);
    while (value = (DbValue){ .text = text, .text_size = sizeof text },
           db_keys_next(names, name, sizeof name, &value) == OK) {
        CHECK(db_keys_enter(names, &fields) == OK);
        while (value = (DbValue){ .text = text, .text_size = sizeof text },
               db_keys_next(fields, field, sizeof field, &value) == OK) {
            CHECK(strcmp(field, "id") != 0 && strcmp(field, "device") != 0);
            count++;
        }
        db_keys_end(fields);
        snprintf(field, sizeof field, "%s/id", name);
        CHECK(db_get_int(db, field, &id) == OK && id != 0); /* the list had 0 */
    }
    db_keys_end(names);
    CHECK(count == 5 + 5 + 3 + 4);

    /* Nobody sets them, and then nothing else of that flush is done. */
    CHECK(db_set_bool(db, "two.txt/executable", true) == OK && db_set_int(db, "two.txt/id", 5) == OK);
    CHECK(db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    CHECK(db_set_int(db, "One.txt/device", 5) == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    Details still = info_of_stream(path_of("two.txt"));
    CHECK(same(&two, &still));

    /* Changed and not flushed, it has none. */
    CHECK(db_set_bool(db, "two.txt/executable", true) == OK);
    CHECK(db_get_int(db, "two.txt/id", &id) == ERROR_NOT_FOUND);
    CHECK(db_flush(db) == OK && db_get_int(db, "two.txt/id", &id) == OK && (uint64_t)id == two.id);
    CHECK(db_close(db) == OK);
    remove_name("link");
    remove_name("inside");
    remove_name("One.txt");
    remove_name("two.txt");
}

/* Open as text and as a database, or mapped. */
static void test_file_opened_otherwise(void)
{
    Details details;
    void *memory;

    put("b.toml", "b = 1\n");
    Database *db = open_db(path_of("b.toml"), OPEN_WRITE);
    Stream *stream = open_stream(path_of("b.toml"), OPEN_WRITE | OPEN_END);
    CHECK(stream_write(stream, "c = 2\n", 6, NULL, 0) == OK);
    CHECK(stream_info(stream, &details) == OK && details.type == RESOURCE_FILE && details.size == 12);
    CHECK(db_info(db, &details) == OK && details.type == RESOURCE_FILE && details.size == 6);
    Block *block = (Block *)&details;
    CHECK(block_from_stream(stream, &block) == ERROR_FILE_OPEN && !block);

    /* Who only reads has no text of its own. */
    Stream *reader = open_stream(path_of("b.toml"), OPEN_READ);
    block = block_of(reader);
    CHECK(contains(block, "b = 1\n") && stream_close(stream) == OK && contains(block, "b = 1\nc = 2\n"));
    CHECK(db_info(db, &details) == OK && details.size == 12);
    CHECK(db_close(db) == OK && stream_close(reader) == OK && block_close(block) == OK);

    block = open_block(path_of("b.toml"), OPEN_WRITE);
    CHECK(block_map(block, &memory) == OK && block_info(block, &details) == OK);
    CHECK(details.type == RESOURCE_FILE && details.size == 12 && block_close(block) == OK);
    remove_name("b.toml");
}

/* ---- A block from a stream ---- */

static void test_block(void)
{
    Block *block, *other;
    Database *db;
    void *memory;
    uint64_t position;

    put("file", "0123456789");
    Stream *stream = open_stream(path_of("file"), OPEN_WRITE);
    CHECK(reads(stream, "01"));
    block = block_of(stream);
    CHECK(contains(block, "0123456789") && block_write(block, 8, "xyz", 3, NULL) == OK);
    CHECK(stream_move(stream, 0, FROM_HERE, &position) == OK && position == 2 && reads(stream, "234"));
    CHECK(block_resize(block, 6) == OK && contains(block, "012345") && reads(stream, "5"));

    /* Mapped, and after the stream closed. */
    CHECK(block_map(block, &memory) == OK && stream_close(stream) == OK);
    memcpy(memory, "ab", 2);
    CHECK(block_write(block, 2, "c", 1, NULL) == OK);
    CHECK(db_open(path_of("file"), OPEN_READ, &db, NULL, 0) == ERROR_FILE_BEING_WRITTEN && !db);
    CHECK(block_close(block) == OK);
    block = open_block(path_of("file"), OPEN_READ);
    CHECK(contains(block, "abc345") && block_close(block) == OK);

    /* Only to read. */
    stream = open_stream(path_of("file"), OPEN_READ);
    block = block_of(stream);
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(block_resize(block, 0) == ERROR_FILE_READ_ONLY && contains(block, "abc345"));
    CHECK(block_close(block) == OK && reads(stream, "abc"));

    /* What the stream did when it opened isn't done again. */
    other = open_block(path_of("file"), OPEN_WRITE);
    Stream *emptied = open_stream(path_of("file"), OPEN_WRITE | OPEN_EMPTY | OPEN_CREATE | OPEN_END);
    CHECK(contains(other, "") && block_write(other, 0, "later", 5, NULL) == OK);
    block = block_of(emptied);
    CHECK(contains(block, "later") && block_write(block, 0, "L", 1, NULL) == OK && contains(other, "Later"));
    CHECK(block_close(block) == OK && block_close(other) == OK && stream_close(emptied) == OK);
    Stream *new = open_stream(path_of("new"), OPEN_WRITE | OPEN_NEW);
    block = block_of(new);
    CHECK(block_write(block, 0, "n", 1, NULL) == OK && contains(block, "n"));
    CHECK(block_close(block) == OK && stream_close(new) == OK);
    remove_name("new");

    /* Without a name. */
    CHECK(stream_close(stream) == OK);
    stream = open_stream(path_of("file"), OPEN_WRITE);
    remove_name("file");
    block = block_of(stream);
    CHECK(stream_close(stream) == OK && contains(block, "Later"));
    CHECK(block_write(block, AT_END, "!", 1, NULL) == OK && contains(block, "Later!"));
    CHECK(block_close(block) == OK);
    CHECK(block_open(path_of("file"), OPEN_READ, &block) == ERROR_FILE_NOT_FOUND);

    /* When all are closed, it can be a database. */
    put("c.toml", "c = 1\n");
    stream = open_stream(path_of("c.toml"), OPEN_WRITE);
    block = block_of(stream);
    CHECK(stream_close(stream) == OK && block_close(block) == OK);
    CHECK(db_close(open_db(path_of("c.toml"), OPEN_READ)) == OK);
    remove_name("c.toml");
}

/* ---- What isn't a file ---- */

static void test_others(void)
{
    MemoryStreamOptions options = { .pipe = true };
    Block *none = (Block *)&options;
    Details details;

    fill(&values, "{\"a\": 1}");
    CHECK(memory_stream_create(&options, &pipe_resource) == OK);
    CHECK(memory_block_create(300, &the_block) == OK);
    Place *place = resolver_add("fake", open_fake, NULL);

    details = info_of_db("/dev/fake/values");
    CHECK(is_bare(&details, RESOURCE_DATABASE, 0));
    details = info_of_stream("/dev/fake/stream");
    CHECK(is_bare(&details, RESOURCE_STREAM, 0));
    Block *block = open_block("/dev/fake/block", OPEN_READ);
    CHECK(block_info(block, &details) == OK && is_bare(&details, RESOURCE_BLOCK, 300));

    Stream *text = open_stream("/dev/fake/values", OPEN_WRITE | OPEN_END);
    CHECK(stream_info(text, &details) == OK && is_bare(&details, RESOURCE_DATABASE, 6));
    CHECK(stream_write(text, "b = 2\n", 6, NULL, 0) == OK);
    CHECK(stream_info(text, &details) == OK && is_bare(&details, RESOURCE_DATABASE, 12));
    Block *text_block = open_block("/dev/fake/values", OPEN_READ);
    CHECK(block_info(text_block, &details) == OK && is_bare(&details, RESOURCE_DATABASE, 6));
    CHECK(block_close(text_block) == OK);

    Stream *writer = open_stream("/dev/fake/pipe", OPEN_WRITE), *reader = open_stream("/dev/fake/pipe", OPEN_READ);
    CHECK(stream_info(reader, &details) == OK && is_bare(&details, RESOURCE_STREAM, 0));
    Database *db = open_db("/dev/fake/values", OPEN_READ);
    Stream *subscription;
    CHECK(db_subscribe(db, "a", &subscription) == OK);

    Stream *const refused[] = { text, writer, reader, subscription };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        none = (Block *)&options;
        CHECK(block_from_stream(refused[i], &none) == ERROR_WRONG_TYPE && !none);
    }
    CHECK(stream_abandon(text) == OK && stream_close(writer) == OK && stream_close(reader) == OK);
    CHECK(stream_close(subscription) == OK);

    /* The resolver's own folders. */
    details = info_of_db("/");
    CHECK(is_bare(&details, RESOURCE_FOLDER, 0));
    Database *top = open_db("/", OPEN_READ);
    CHECK(db_get_int(top, "tmp/id", &(int64_t){ 0 }) == ERROR_NOT_FOUND && db_close(top) == OK);

    resolver_remove(place);
    CHECK(db_info(db, &details) == ERROR_GONE && is_bare(&details, RESOURCE_DATABASE, 0));
    CHECK(block_info(block, &details) == ERROR_GONE);
    CHECK(db_close(db) == OK && block_close(block) == OK);
    memory_stream_remove(pipe_resource);
    memory_block_remove(the_block);
}

/* Without a good image there is nothing to look at. */
static void test_rom(void)
{
    Database *db;

    if (db_open("/rom", OPEN_READ, &db, NULL, 0) != OK)
        return;
    CHECK(db_close(db) == OK);
    check_file("/rom", "settings.toml", true);
    check_file("/rom", "program", false);
    check_file("/rom/folder", "inside.txt", false);
    Details told = entry("/rom", "folder"), inside = info_of_db("/rom/folder"), top = info_of_db("/rom");
    CHECK(same(&told, &inside) && top.id != 0 && top.id != inside.id && top.device == inside.device);
    Details file = info_of_stream("/rom/folder/inside.txt"), link = info_of_stream("/rom/link");
    CHECK(is_same_file(&file, &link) && file.read_only && file.size == 600);
    Details tmp = info_of_db("/tmp");
    CHECK(tmp.device != top.device);

    Stream *stream = open_stream("/rom/settings.toml", OPEN_READ);
    Block *block = block_of(stream);
    char start[7];
    CHECK(stream_close(stream) == OK && block_read(block, 0, start, 7, NULL) == OK);
    CHECK(memcmp(start, "[sound]", 7) == 0 && block_write(block, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(block_close(block) == OK);
}

/* ---- Cards ---- */

static bool is_there(const char *path)
{
    Database *db;
    Error e = db_open(path, OPEN_READ, &db, NULL, 0);

    return e == OK && db_close(db) == OK;
}

static bool is_block_refused(Stream *stream)
{
    Block *block;
    Error e = block_from_stream(stream, &block);

    if (e == OK) /* one that is as useless as the stream */
        CHECK(block_read(block, 0, &(char){ 0 }, 1, NULL) == ERROR_GONE && block_close(block) == OK);
    return e == ERROR_GONE && !block;
}

static void test_cards(void)
{
    Details details;

    /* The first thing in two empty cards has the same id. */
    folder = "/sd2";
    put_in(&cards[1]);
    WAIT_SOON(is_there("/sd2"));
    put_in(&cards[2]);
    WAIT_SOON(is_there("/sd3"));
    put("first", "1");
    folder = "/sd3";
    put("first", "1");
    Details one = info_of_stream("/sd2/first"), other = info_of_stream("/sd3/first");
    CHECK(one.id == other.id && one.id != 0 && one.device != other.device);

    /* Out and in again. */
    Stream *stream = open_stream("/sd3/first", OPEN_READ);
    Block *block = block_of(stream);
    Database *db = open_db("/sd3", OPEN_READ);
    take_out(&cards[2]);
    WAIT_SOON(!is_there("/sd3"));
    CHECK(stream_info(stream, &details) == ERROR_GONE && block_info(block, &details) == ERROR_GONE);
    CHECK(db_info(db, &details) == ERROR_GONE);
    WAIT_SOON(is_block_refused(stream)); /* once fs has told the resolver */
    CHECK(is_block_refused(stream));
    put_in(&cards[2]);
    WAIT_SOON(is_there("/sd3"));
    Details again = info_of_stream("/sd3/first");
    CHECK(again.id == other.id && again.device != other.device && again.device != one.device);
    CHECK(stream_info(stream, &details) == ERROR_GONE);
    CHECK(stream_close(stream) == OK && block_close(block) == OK && db_close(db) == OK);
}

/* ---- Several threads ---- */

#define THREADS 4
#define ROUNDS 1250 /* of each, in /tmp and again in a card: 10,000 in all */

static atomic_int ended;

/* All with the same two names. */
static void change_and_ask(void *arg)
{
    int number = *(int *)arg;
    char path[64];

    snprintf(path, sizeof path, "%s/shared", folder);
    for (int i = 0; i < ROUNDS; i++) {
        Details details;
        Stream *stream;
        Block *block;
        Database *db;

        Error e = stream_open(path, OPEN_WRITE | OPEN_CREATE, &stream, 0);
        CHECK(e == OK);
        if (e != OK)
            break;
        CHECK(stream_info(stream, &details) == OK && details.type == RESOURCE_FILE && details.size <= 4);
        CHECK(details.device != 0 && block_from_stream(stream, &block) == OK);
        CHECK(block_write(block, (uint64_t)number, "x", 1, NULL) == OK && stream_close(stream) == OK);
        CHECK(block_info(block, &details) == OK && details.size > (uint64_t)number && details.size <= 4);
        if (i % 4 == number) {
            CHECK(db_open(folder, OPEN_WRITE, &db, NULL, 0) == OK && db_info(db, &details) == OK);
            /* Another thread may have been faster. */
            e = i % 8 < 4 ? db_remove(db, "shared") : db_move(db, "shared", db, "other", true);
            CHECK(e == OK || e == ERROR_NOT_FOUND);
            e = db_flush(db);
            CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
            db_abandon(db);
            CHECK(block_info(block, &details) == OK && details.size <= 4);
        }
        CHECK(block_close(block) == OK);
    }
    atomic_fetch_add(&ended, 1);
}

static void test_threads(void)
{
    static int numbers[THREADS];
    Database *db;

    atomic_store(&ended, 0);
    for (int i = 0; i < THREADS; i++) {
        numbers[i] = i;
        CHECK(thread_create("info", change_and_ask, &numbers[i], STACK, PRIORITY_NORMAL));
    }
    WAIT_SOON(atomic_load(&ended) == THREADS);
    CHECK(atomic_load(&ended) == THREADS);
    if (atomic_load(&ended) != THREADS)
        test_end();
    thread_sleep(100); /* their stacks are freed */
    db = open_db(folder, OPEN_WRITE);
    static const char *const names[] = { "shared", "other" };
    for (int i = 0; i < 2; i++)
        if (db_get_type(db, names[i], &(DbType){ 0 }) == OK)
            CHECK(db_remove(db, names[i]) == OK);
    CHECK(db_close(db) == OK);
}

static void test_leaks(void)
{
    size_t before = 0;

    for (int i = 0; i < 51; i++) {
        Details details;
        void *memory;

        if (i == 1)
            before = mem_free_size();
        put("leak", "abc");
        Stream *stream = open_stream(path_of("leak"), OPEN_WRITE);
        Block *block = block_of(stream), *other = block_of(stream);
        CHECK(block_map(block, &memory) == OK && block_info(other, &details) == OK);
        CHECK(stream_close(stream) == OK && block_close(block) == OK);
        remove_name("leak");
        CHECK(block_close(other) == OK);
    }
    CHECK(mem_free_size() + 4096 > before);
}

static void test_files_in(const char *where)
{
    folder = where;
    test_fields();
    test_changes();
    test_identity();
    test_file_opened_otherwise();
    test_block();
    test_many_ids(folder, 100);
    test_threads();
    test_leaks();
}

void kernel_main(void)
{
    make_card(&cards[0], 4000, 1); /* 2 MB */
    make_card(&cards[1], 1000, 1);
    make_card(&cards[2], 1000, 1);
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    drivers_start(drivers);
    fs_start();
    test_files_in("/tmp");
    test_others();
    test_rom();
    put_in(&cards[0]);
    WAIT_SOON(is_there("/sd"));
    test_files_in("/sd");
    test_cards();
    drivers_stop();
    test_end();
}
