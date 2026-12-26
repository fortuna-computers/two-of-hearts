/* The emulator's NVRAM, through nvram.h, and its folder as someone at the PC sees it. A restart
 * of the driver stands for turning the computer off and on. */
#include "devices/nvram.h"

#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pc.h"
#include "test.h"

static Device *current;
static char folder[PATH_MAX - 64];

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
}

static NvramEvents events = { .common = { DEVICE_NVRAM, added_event, removed_event } };

static bool off_and_on(void)
{
    return driver_restart(&nvram_driver.common) == OK && current;
}

static Error set(const char *name, const char *text)
{
    return nvram_set(current, name, text, strlen(text));
}

static bool has(const char *name, const void *data, size_t size)
{
    static char found[NVRAM_VALUE_MAX];
    size_t got = 0;

    return nvram_get(current, name, found, sizeof found, &got) == OK && got == size &&
           memcmp(found, data, size) == 0;
}

static bool has_text(const char *name, const char *text)
{
    return has(name, text, strlen(text));
}

static bool has_none(const char *name)
{
    char found[8];
    size_t got;

    return nvram_get(current, name, found, sizeof found, &got) == ERROR_NVRAM_NO_VALUE;
}

static int count_files(void)
{
    DIR *d = opendir(folder);
    const struct dirent *entry;
    int count = 0;

    CHECK(d != NULL);
    while (d && (entry = readdir(d)))
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0)
            count++;
    if (d)
        closedir(d);
    return count;
}

static void write_file(const char *name, const char *text)
{
    char path[PATH_MAX];

    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void test_values(void)
{
    CHECK(strcmp(current->name, "PC NVRAM") == 0);
    CHECK(has_none("a") && nvram_remove(current, "a") == ERROR_NVRAM_NO_VALUE);
    CHECK(set("a", "a long value") == OK && has_text("a", "a long value"));
    CHECK(set("a", "short") == OK && has_text("a", "short"));
    CHECK(off_and_on() && has_text("a", "short"));
    CHECK(nvram_remove(current, "a") == OK && has_none("a"));
    CHECK(nvram_remove(current, "a") == ERROR_NVRAM_NO_VALUE);
    CHECK(off_and_on() && has_none("a") && count_files() == 0);
}

static void test_sizes(void)
{
    static char large[NVRAM_VALUE_MAX + 1];
    size_t got;

    for (size_t i = 0; i < sizeof large; i++)
        large[i] = (char)(i * 7);
    CHECK(nvram_set(current, "a", large, 1) == OK && has("a", large, 1));
    CHECK(nvram_set(current, "a", large, NVRAM_VALUE_MAX) == OK);
    CHECK(has("a", large, NVRAM_VALUE_MAX));
    CHECK(nvram_set(current, "a", large, 0) == ERROR_BAD_REQUEST);
    CHECK(nvram_set(current, "a", large, NVRAM_VALUE_MAX + 1) == ERROR_BAD_REQUEST);
    CHECK(has("a", large, NVRAM_VALUE_MAX));

    CHECK(set("123456789012345", "15") == OK && has_text("123456789012345", "15"));
    CHECK(set("", "0") == ERROR_BAD_REQUEST);
    CHECK(set("1234567890123456", "16") == ERROR_BAD_REQUEST);
    CHECK(nvram_get(current, "", large, 1, &got) == ERROR_BAD_REQUEST);
    CHECK(nvram_get(current, "1234567890123456", large, 1, &got) == ERROR_BAD_REQUEST);
    CHECK(nvram_remove(current, "") == ERROR_BAD_REQUEST);
    CHECK(nvram_remove(current, "1234567890123456") == ERROR_BAD_REQUEST);
    CHECK(nvram_remove(current, "123456789012345") == OK && nvram_remove(current, "a") == OK);
}

static void test_small_buffer(void)
{
    char buffer[4] = "xyz";
    size_t got = 0;

    CHECK(set("a", "12345") == OK);
    CHECK(nvram_get(current, "a", buffer, sizeof buffer, &got) == ERROR_BAD_REQUEST);
    CHECK(got == 5 && memcmp(buffer, "xyz", 4) == 0);
    CHECK(nvram_get(current, "a", NULL, 0, &got) == ERROR_BAD_REQUEST && got == 5);
    CHECK(nvram_remove(current, "a") == OK);
}

static void test_names(void)
{
    static const char *const names[] = {
        "a/b", "..", ".", ".new", "a%2Fb", "\xc3\xa9", "A", "a", "a b", "\n",
        /* 15 bytes, all of them changed in the file's name */
        "///////////////",
    };
    const int count = sizeof names / sizeof names[0];

    for (int i = 0; i < count; i++)
        CHECK(set(names[i], names[i]) == OK);
    CHECK(count_files() == count);
    CHECK(off_and_on());
    for (int i = 0; i < count; i++)
        CHECK(has_text(names[i], names[i]));
    for (int i = 0; i < count; i++)
        CHECK(nvram_remove(current, names[i]) == OK);
    CHECK(count_files() == 0);
}

static void test_full(void)
{
    static char data[NVRAM_VALUE_MAX];
    char name[] = "0";
    int count = 0;
    Error e;

    memset(data, 'x', sizeof data);
    for (; (e = nvram_set(current, name, data, 1000)) == OK && count < 100; name[0]++)
        count++;
    CHECK(e == ERROR_NVRAM_FULL && count == 15); /* 16 KB / 1032 */
    CHECK(has_none(name));
    CHECK(off_and_on());
    for (name[0] = '0'; name[0] < '0' + count; name[0]++)
        CHECK(has(name, data, 1000));

    memset(data, 'y', sizeof data);
    CHECK(nvram_set(current, "0", data, 1000) == OK && has("0", data, 1000));
    CHECK(nvram_set(current, "0", data, 4096) == ERROR_NVRAM_FULL && has("0", data, 1000));
    CHECK(nvram_remove(current, "1") == OK);
    CHECK(nvram_set(current, "new", data, 1000) == OK);
    CHECK(nvram_remove(current, "new") == OK && nvram_remove(current, "0") == OK);
    for (name[0] = '2'; name[0] < '0' + count; name[0]++)
        CHECK(nvram_remove(current, name) == OK);
}

static void test_by_hand(void)
{
    char path[PATH_MAX];

    /* What a power cut left behind. */
    write_file(".new", "half a val");
    CHECK(off_and_on());
    CHECK(set("a", "1") == OK && has_text("a", "1") && count_files() == 1);

    snprintf(path, sizeof path, "%s/a", folder);
    CHECK(unlink(path) == 0 && has_none("a"));
    write_file("a", "from the PC");
    CHECK(has_text("a", "from the PC"));
    write_file("a", "");
    CHECK(has_none("a"));

    /* The whole folder. */
    CHECK(unlink(path) == 0 && rmdir(folder) == 0);
    CHECK(has_none("a") && set("a", "1") == ERROR_NO_ANSWER);
    CHECK(off_and_on() && set("a", "1") == OK && has_text("a", "1"));
}

static void test_cannot_save(void)
{
    if (geteuid() == 0)
        return; /* root may write everywhere */
    CHECK(chmod(folder, 0500) == 0);
    CHECK(set("a", "2") == ERROR_NO_ANSWER && nvram_remove(current, "a") == ERROR_NO_ANSWER);
    CHECK(has_text("a", "1"));
    CHECK(chmod(folder, 0700) == 0);
    CHECK(set("a", "2") == OK && has_text("a", "2"));
}

static void test_no_folder(void)
{
    char path[PATH_MAX];

    snprintf(path, sizeof path, "%s/a", folder);
    CHECK(unlink(path) == 0 && rmdir(folder) == 0);
    FILE *file = fopen(folder, "w");
    CHECK(file && fclose(file) == 0);
    CHECK(driver_restart(&nvram_driver.common) == ERROR_NO_ANSWER && !current);
    CHECK(unlink(folder) == 0);
    CHECK(off_and_on() && has_none("a"));
}

void kernel_main(void)
{
    snprintf(folder, sizeof folder, "%s/nvram", folder_path());
    events_register(&events.common);
    drivers_start(platform_drivers);
    test_values();
    test_sizes();
    test_small_buffer();
    test_names();
    test_full();
    test_by_hand();
    test_cannot_save();
    test_no_folder();
    drivers_stop();
    CHECK(!current);
    test_end();
}
