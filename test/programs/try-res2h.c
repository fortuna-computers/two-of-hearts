/* For Andre to try res2h: it says what it does, and what should be seen. In the end "all done" and 0, or what failed
 * and 1. Also run by test/user/library.py. */
#include <string.h>

#include "res2h/res2h.h"
#include "say.h"

#define PATH "/tmp/try-res2h.toml"
#define SHARED "/shared/try-res2h"
#define TEXT "name = \"Two of Hearts\"\ncards = 2\n"

/* Ends the step if the call gave an error. */
#define TRY(call)                                                                  \
    do {                                                                           \
        Error error = (call);                                                      \
        if (error != OK) {                                                         \
            say("failed: %s: %s\n", #call, res2h_error_text(error));               \
            return false;                                                          \
        }                                                                          \
    } while (0)

static bool write_file(void)
{
    Stream *stream;

    say("1. Writes two lines in " PATH ", as a stream.\n");
    TRY(res2h_stream_open(PATH, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0));
    TRY(res2h_stream_write(stream, TEXT, strlen(TEXT), NULL, FOREVER));
    TRY(res2h_stream_close(stream));
    return true;
}

static bool read_stream(void)
{
    Stream *stream;
    char text[100];
    size_t got;

    say("2. Reads it as a stream. You should see a name, and the number of cards:\n");
    TRY(res2h_stream_open(PATH, OPEN_READ, &stream, 0));
    TRY(res2h_stream_read(stream, text, sizeof text - 1, &got, 0));
    TRY(res2h_stream_close(stream));
    text[got] = '\0';
    say("%s", text);
    return true;
}

static bool read_block(void)
{
    Block *block;
    char text[14] = "";
    uint64_t size;

    say("3. Reads 13 bytes from the middle, as a block. You should see Two of Hearts:\n");
    TRY(res2h_block_open(PATH, OPEN_READ, &block));
    TRY(res2h_block_read(block, 8, text, 13, NULL));
    TRY(res2h_block_size(block, &size));
    TRY(res2h_block_close(block));
    say("%s\nThe file has %d bytes; it should be %d.\n", text, (int)size, (int)strlen(TEXT));
    return true;
}

static bool change_values(void)
{
    Database *db;
    int64_t cards;

    say("4. Changes the cards to 3, as a database, and reads them again. You should see 3:\n");
    TRY(res2h_db_open(PATH, OPEN_WRITE, &db, NULL, 0));
    TRY(res2h_db_set_int(db, "cards", 3));
    TRY(res2h_db_close(db));
    TRY(res2h_db_open(PATH, OPEN_READ, &db, NULL, 0));
    TRY(res2h_db_get_int(db, "cards", &cards));
    TRY(res2h_db_close(db));
    say("%d\n", (int)cards);
    return true;
}

static bool copy_move(void)
{
    Res2hInfo info = { 0 };

    say("5. Copies the file, and renames the copy. Both should be there, with 33 bytes: yes\n");
    TRY(res2h_copy(PATH, PATH ".copy", true));
    TRY(res2h_move(PATH ".copy", PATH ".old", true));
    TRY(res2h_info_at(PATH ".old", &info));
    say("%s\n", res2h_exists(PATH) && info.size == strlen(TEXT) ? "yes" : "no");
    TRY(res2h_remove(PATH ".old"));
    return true;
}

static bool create(void)
{
    Database *db;
    int64_t cards;

    say("6. Creates a database in /shared, and writes 52 cards in it. You should see 52:\n");
    TRY(res2h_create_database(SHARED));
    TRY(res2h_db_open(SHARED, OPEN_WRITE, &db, NULL, 0));
    TRY(res2h_db_set_int(db, "cards", 52));
    TRY(res2h_db_close(db));
    TRY(res2h_db_open(SHARED, OPEN_READ, &db, NULL, 0));
    TRY(res2h_db_get_int(db, "cards", &cards));
    TRY(res2h_db_close(db));
    say("%d\n", (int)cards);
    return true;
}

static bool remove_all(void)
{
    say("7. Removes the file and the database. Neither should be there: gone\n");
    TRY(res2h_remove(PATH));
    TRY(res2h_remove(SHARED));
    say("%s\n", res2h_exists(PATH) || res2h_exists(SHARED) ? "still there" : "gone");
    return true;
}

int main(void)
{
    if (!write_file() || !read_stream() || !read_block() || !change_values() || !copy_move() || !create() ||
        !remove_all())
        return 1;
    say("all done\n");
    return 0;
}
