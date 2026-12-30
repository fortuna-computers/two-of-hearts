/* /settings/secrets, with a card in memory and an NVRAM that is a variable, so the board's own key isn't touched. */
#include "settings-tests.h"

#include "block.h"
#include "devices/nvram.h"
#include "settings/secrets.h"
#include "stored.h"

#define PATH "/settings/secrets"
#define FILE_PATH "/sd/settings/secrets"
#define OLD_PATH "/sd/settings/secrets.old"
#define CANT "settings: ERROR: /sd/settings/secrets: can't be decrypted: "

/* ---- The NVRAM: one value ---- */

static struct {
    uint8_t bytes[64];
    size_t size; /* 0: there is none */
    unsigned sets;
    Error get_fails, set_fails; /* or OK */
    unsigned unanswered;        /* so many gets */
    bool absent; /* the driver has no device */
    Device *device;
} nvram;

static Error get(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    (void)d;
    CHECK(strcmp(name, "secrets-key") == 0);
    if (nvram.unanswered > 0) {
        nvram.unanswered--;
        return ERROR_NO_ANSWER;
    }
    if (nvram.get_fails)
        return nvram.get_fails;
    if (nvram.size == 0)
        return ERROR_NVRAM_NO_VALUE;
    *got = nvram.size;
    if (nvram.size > size)
        return ERROR_BAD_REQUEST;
    memcpy(to, nvram.bytes, nvram.size);
    return OK;
}

static Error set(Device *d, const char *name, const void *from, size_t size)
{
    (void)d;
    CHECK(strcmp(name, "secrets-key") == 0 && size <= sizeof nvram.bytes);
    if (nvram.set_fails)
        return nvram.set_fails;
    memcpy(nvram.bytes, from, size);
    nvram.size = size;
    nvram.sets++;
    return OK;
}

static Error remove_value(Device *d, const char *name)
{
    (void)d;
    (void)name;
    if (nvram.size == 0)
        return ERROR_NVRAM_NO_VALUE;
    nvram.size = 0;
    return OK;
}

static Error start_nvram(void);
static void stop_nvram(void) {}

static NvramDriver nvram_driver_here = {
    .common = { .part = { .name = "nvram" }, .type = "nvram", .start = start_nvram, .stop = stop_nvram },
    .get = get,
    .set = set,
    .remove = remove_value,
};

static void add_nvram(void)
{
    nvram.device = device_add(&nvram_driver_here.common, "a variable", NULL);
    CHECK(nvram.device != NULL);
}

static Error start_nvram(void)
{
    if (!nvram.absent)
        add_nvram();
    return OK;
}

/* ---- Help ---- */

typedef struct {
    uint8_t bytes[1024];
    size_t size;
} Bytes;

/* False: there is no file. */
static bool read_file(const char *path, Bytes *file)
{
    Block *block;
    Error e = block_open(path, OPEN_READ, &block);

    memset(file, 0, sizeof *file);
    if (e != OK) {
        CHECK(e == ERROR_FILE_NOT_FOUND);
        return false;
    }
    CHECK(block_read(block, 0, file->bytes, sizeof file->bytes, &file->size) == OK && block_close(block) == OK);
    return true;
}

static bool exists(const char *path)
{
    static Bytes ignored;

    return read_file(path, &ignored);
}

static void write_file(const char *path, const void *bytes, size_t size)
{
    Block *block;

    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    CHECK(block_write(block, 0, bytes, size, NULL) == OK && block_close(block) == OK);
}

static bool file_has(const char *path, const Bytes *expected)
{
    static Bytes got;

    return read_file(path, &got) && got.size == expected->size && memcmp(got.bytes, expected->bytes, got.size) == 0;
}

static bool has_text(const Bytes *file, const char *text)
{
    for (size_t i = 0; i + strlen(text) <= file->size; i++)
        if (memcmp(file->bytes + i, text, strlen(text)) == 0)
            return true;
    return false;
}

static Error save_password(const char *password)
{
    Database *db = open_db(PATH, OPEN_WRITE);
    Error e = type_error(db, "wifi") == ERROR_NOT_FOUND ? db_set_empty(db, "wifi", DB_OBJECT) : OK;

    if (e == OK)
        e = db_set_text(db, "wifi/home", password);
    if (e == OK)
        e = db_flush(db);
    db_abandon(db);
    return e;
}

/* NULL: there is none. A new opening, so the file is looked at. */
static bool password_is(const char *password)
{
    char got[64];
    Database *db = open_db(PATH, OPEN_READ);
    Error e = db_get_text(db, "wifi/home", got, sizeof got, NULL);

    CHECK(e == OK || e == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);
    return e == OK ? password && strcmp(got, password) == 0 : !password;
}

/* Both files, and the key. */
static void start_again(void)
{
    if (exists(FILE_PATH))
        CHECK(remove_in("/sd/settings", "secrets") == OK);
    if (exists(OLD_PATH))
        CHECK(remove_in("/sd/settings", "secrets.old") == OK);
    nvram.size = 0;
    nvram.sets = 0;
}

/* A file that a new key made, with a password. */
static void begin_with(const char *password, Bytes *file)
{
    start_again();
    CHECK(save_password(password) == OK && read_file(FILE_PATH, file) && nvram.sets == 1);
}

/* ---- The tests ---- */

/* First of all: the NVRAM was never there. */
static void test_no_nvram(void)
{
    static Bytes file;
    static uint8_t key[SECRETS_KEY_SIZE];
    size_t got;

    CHECK(stored_get("secrets-key", key, sizeof key, &got) == ERROR_GONE);
    CHECK(save_password("a") == ERROR_SETTINGS_NO_CARD);
    card_in();
    CHECK(password_is(NULL) && save_password("a") == ERROR_GONE && !read_file(FILE_PATH, &file));

    nvram.absent = false;
    add_nvram();
    CHECK(save_password("a") == OK && password_is("a") && read_file(FILE_PATH, &file));

    /* It goes away. */
    nvram.absent = true;
    device_remove(nvram.device);
    CHECK(password_is(NULL) && save_password("b") == ERROR_GONE && file_has(FILE_PATH, &file));
    CHECK(!exists(OLD_PATH) && logged(CANT "the key can't be read from the NVRAM\n") >= 1);
    nvram.absent = false;
    add_nvram();
    CHECK(password_is("a"));
}

static void test_stored(void)
{
    char got[8];
    size_t size = 0;

    start_again();
    CHECK(stored_get("secrets-key", got, sizeof got, &size) == ERROR_NVRAM_NO_VALUE);
    CHECK(stored_set("secrets-key", "abc", 3) == OK);
    CHECK(stored_get("secrets-key", got, sizeof got, &size) == OK && size == 3 && memcmp(got, "abc", 3) == 0);
    CHECK(stored_get("secrets-key", got, 2, &size) == ERROR_BAD_REQUEST && size == 3);
    CHECK(stored_remove("secrets-key") == OK && stored_remove("secrets-key") == ERROR_NVRAM_NO_VALUE);
}

static void test_saving(void)
{
    static Bytes first, second;
    Database *db;

    start_again();
    CHECK(password_is(NULL) && nvram.sets == 0 && nvram.size == 0 && !read_file(FILE_PATH, &first)); /* only reading */
    begin_with("very hidden", &first);
    CHECK(nvram.size == SECRETS_KEY_SIZE && password_is("very hidden"));
    CHECK(memcmp(first.bytes, "2hSecr01", 8) == 0);
    CHECK(!has_text(&first, "hidden") && !has_text(&first, "wifi") && !has_text(&first, "home"));

    /* The same key, but another file. */
    CHECK(save_password("very hidden") == OK && nvram.sets == 1 && read_file(FILE_PATH, &second));
    CHECK(second.size == first.size && memcmp(first.bytes + 8, second.bytes + 8, first.size - 8) != 0);

    /* As any other database: several values, a comment, one that goes. */
    db = open_db(PATH, OPEN_WRITE);
    CHECK(db_set_int(db, "number", 5) == OK && db_set_comment(db, "number", "Five") == OK && db_flush(db) == OK);
    CHECK(int_of(db, "number") == 5 && comment_is(db, "number", "Five"));
    CHECK(file_is(PATH, "# Five\nnumber = 5\n\n[wifi]\nhome = \"very hidden\"\n"));
    CHECK(db_remove(db, "number") == OK && db_flush(db) == OK && type_error(db, "number") == ERROR_NOT_FOUND);
    CHECK(db_set_null(db, "nothing") != OK || db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    CHECK(db_close(db) == OK && password_is("very hidden") && !exists(OLD_PATH));
    CHECK(logged("hidden") == 0);
}

/* The text is edited, and only then encrypted. */
static void test_text(void)
{
    static const char edited[] = "[wifi]\nhome = \"changed\"\n";
    static Bytes file;
    Block *block;
    int line;

    begin_with("before", &file);
    CHECK(file_is(PATH, "[wifi]\nhome = \"before\"\n"));
    CHECK(block_open(PATH, OPEN_WRITE, &block) == OK && block_resize(block, 0) == OK);
    CHECK(block_write(block, 0, edited, sizeof edited - 1, NULL) == OK);
    CHECK(block_flush(block, &line) == OK && block_close(block) == OK);
    CHECK(password_is("changed") && file_is(PATH, edited) && read_file(FILE_PATH, &file) && !has_text(&file, "changed"));
}

/* It can't be decrypted: empty, a line in the log, and the next save puts it aside. */
static void check_put_aside(const char *why, unsigned new_keys)
{
    static Bytes file, now;
    static char line[160];
    unsigned sets = nvram.sets;

    snprintf(line, sizeof line, CANT "%s\n", why);
    unsigned before = logged(line);
    CHECK(read_file(FILE_PATH, &file));
    CHECK(password_is(NULL) && logged(line) == before + 1 && file_has(FILE_PATH, &file));
    CHECK(nvram.sets == sets && !exists(OLD_PATH));
    put_file(OLD_PATH, "an earlier one");
    CHECK(save_password("new") == OK && password_is("new") && nvram.sets == sets + new_keys);
    CHECK(file_has(OLD_PATH, &file) && read_file(FILE_PATH, &now) && now.size > SECRETS_HEADER_SIZE);
    CHECK(save_password("newer") == OK && password_is("newer") && file_has(OLD_PATH, &file)); /* only once */
}

static void test_cant_decrypt(void)
{
    static const char damaged[] = "the file is damaged, or was encrypted with another key";
    static Bytes file;

    begin_with("a", &file); /* a card of another computer */
    nvram.bytes[0] ^= 1;
    check_put_aside(damaged, 0);

    begin_with("a", &file);
    file.bytes[file.size - 1] ^= 1;
    write_file(FILE_PATH, file.bytes, file.size);
    check_put_aside(damaged, 0);

    begin_with("a", &file); /* the NVRAM was erased */
    nvram.size = 0;
    check_put_aside("there is no key in the NVRAM", 1);

    begin_with("a", &file); /* a value that is no key */
    nvram.size = 16;
    check_put_aside("there is no key in the NVRAM", 1);
    begin_with("a", &file);
    nvram.size = 40;
    check_put_aside("there is no key in the NVRAM", 1);

    begin_with("a", &file);
    write_file(FILE_PATH, file.bytes, SECRETS_HEADER_SIZE - 1);
    check_put_aside("the file is too short", 0);

    begin_with("a", &file);
    write_file(FILE_PATH, "[wifi]\nhome = \"written on a PC, and not encrypted\"\n", 51);
    check_put_aside("it isn't a file of secrets, or is of another version", 0);

    /* An empty one isn't a mistake. */
    begin_with("a", &file);
    write_file(FILE_PATH, "", 0);
    CHECK(password_is(NULL) && save_password("b") == OK && password_is("b") && !exists(OLD_PATH));
}

/* Nothing on the card changes, and no new key takes the place of one that may still be there. */
static void test_nvram_fails(void)
{
    static Bytes file;

    begin_with("a", &file);
    nvram.get_fails = ERROR_BAD_REQUEST;
    CHECK(password_is(NULL) && save_password("b") == ERROR_BAD_REQUEST);
    nvram.get_fails = OK;
    CHECK(file_has(FILE_PATH, &file) && !exists(OLD_PATH) && nvram.sets == 1);
    CHECK(password_is("a")); /* it is read again, though the file is the same */

    nvram.unanswered = 1; /* its driver is restarted, and the call made again */
    CHECK(password_is("a"));

    nvram.get_fails = ERROR_NO_ANSWER; /* the driver gives up, already in the read before the save */
    CHECK(password_is(NULL) && save_password("b") == ERROR_GONE);
    nvram.get_fails = OK;
    CHECK(file_has(FILE_PATH, &file) && !exists(OLD_PATH) && nvram.sets == 1);
    CHECK(driver_restart(&nvram_driver_here.common) == OK && password_is("a"));

    start_again();
    nvram.set_fails = ERROR_NVRAM_FULL;
    CHECK(save_password("b") == ERROR_NVRAM_FULL && !read_file(FILE_PATH, &file));
    nvram.set_fails = OK;

    begin_with("a", &file);
    nvram.size = 0;
    nvram.set_fails = ERROR_NVRAM_FULL;
    CHECK(password_is(NULL) && save_password("b") == ERROR_NVRAM_FULL);
    nvram.set_fails = OK;
    CHECK(file_has(FILE_PATH, &file) && !exists(OLD_PATH));
}

static void test_full_card(void)
{
    enum { PIECE = 512, LONG = 20000 };
    static char piece[PIECE];
    static Bytes file;
    char *text = mem_alloc(LONG + 1);
    Database *db;
    Stream *stream;

    begin_with("a", &file);
    CHECK(stream_open("/sd/filler", OPEN_WRITE | OPEN_CREATE, &stream, 0) == OK);
    while (stream_write(stream, piece, PIECE, NULL, 0) == OK)
        ;
    CHECK(stream_close(stream) == OK);
    memset(text, 'x', LONG);
    text[LONG] = '\0';
    db = open_db(PATH, OPEN_WRITE);
    CHECK(db_set_text(db, "long", text) == OK && db_flush(db) == ERROR_FILE_NO_SPACE);
    CHECK(file_has(FILE_PATH, &file) && remove_in("/sd", "filler") == OK);
    CHECK(db_flush(db) == OK && db_close(db) == OK && password_is("a"));
    mem_free(text);
}

static void test_removing(void)
{
    static Bytes file;
    Database *db;

    begin_with("a", &file);
    db = open_db(PATH, OPEN_READ);
    CHECK(remove_in("/settings", "secrets") == OK && !read_file(FILE_PATH, &file));
    CHECK(type_error(db, "wifi/home") == ERROR_NOT_FOUND && db_close(db) == OK);
    CHECK(remove_in("/settings", "secrets") == OK); /* nothing to do */
    CHECK(save_password("b") == OK && nvram.sets == 1 && password_is("b"));
}

/* The card is taken out, and comes back. */
static void test_card(void)
{
    static Bytes file;

    begin_with("a", &file);
    card_out();
    CHECK(password_is(NULL) && save_password("b") == ERROR_SETTINGS_NO_CARD);
    card_in();
    CHECK(password_is("a") && file_has(FILE_PATH, &file));
}

static void test_leaks(void)
{
    size_t before = 0;

    start_again();
    for (int i = 0; i < 31; i++) {
        CHECK(save_password("a") == OK && password_is("a"));
        nvram.bytes[0] ^= 1;
        CHECK(password_is(NULL) && save_password("b") == OK);
        if (i == 0)
            before = mem_free_size();
    }
    size_t after = mem_free_size();
    log_info("test", "free before %u, after %u", (unsigned)before, (unsigned)after);
#ifdef __riscv /* the PC's free memory is that of all programs */
    CHECK(after + 2048 > before);
#endif
}

void kernel_main(void)
{
    static Driver *const both[] = { &driver.common, &nvram_driver_here.common, NULL };

    make_card(&cards[0], 8000, 2); /* 4 MB */
    nvram.absent = true;
    resolver_init();
    fs_init();
    rom_init();
    stored_init();
    settings_init();
    drivers_start(both);
    fs_start();
    test_no_nvram();
    test_stored();
    test_saving();
    test_text();
    test_cant_decrypt();
    test_nvram_fails();
    test_full_card();
    test_removing();
    test_card();
    test_leaks();
    drivers_stop();
    test_end();
}
