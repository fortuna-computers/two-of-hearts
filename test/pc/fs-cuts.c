/* Power cuts. A series of changes is recorded, write by write; then the card is built as it was
 * after each write, and also with only some of the writes since the last flush, since a disk may
 * do them in another order. Each such card must mount, have the "not finished" mark if it isn't
 * finished, and have at most lost space. One process for each format. */
#include <sys/wait.h>

#include "fs/fat.h"

#include "../kernel/file-tests.h"
#include "fs/dates.h"
#include "fs/files.h"
#include "image.h"

#define NAMES 5
#define MAX_WRITES 4000
#define MAX_CUTS 200 /* spread over the writes */

/* ---- Recording ---- */

typedef struct {
    uint64_t sector;
    uint32_t count; /* 0: a flush */
    uint8_t *data;
    int step; /* of the series */
} Write;

static Write writes[MAX_WRITES];
static unsigned write_count;
static int step;
static Image image;

static Error record_write(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    CHECK(write_count < MAX_WRITES);
    Write *w = &writes[write_count++];
    *w = (Write){ sector, count, malloc(count * SECTOR_SIZE), step };
    memcpy(w->data, from, count * SECTOR_SIZE);
    return image_write(s, sector, count, from);
}

static Error record_flush(Sectors *s)
{
    (void)s;
    CHECK(write_count < MAX_WRITES);
    writes[write_count++] = (Write){ .step = step };
    return OK;
}

/* ---- The series ---- */

/* What each file has after a step: its letter and how many times, or 0 if there is no file. */
typedef struct {
    char letter;
    unsigned size;
} Content;

static const char *const names[NAMES] = { "one", "folder/A long name for two", "three", "four",
                                          "folder/five" };

typedef struct {
    enum { PUT, APPEND, CUT, RENAME, REMOVE, FILL_FOLDER, REMOVE_OPEN, REPLACE } what;
    int name, to;
    Content content; /* PUT, REPLACE: all of it. APPEND, CUT: the new size */
} Step;

static const Step steps[] = {
    { PUT, 0, 0, { 'a', 3000 } },   { PUT, 1, 0, { 'b', 20000 } }, { PUT, 2, 0, { 'c', 100 } },
    { APPEND, 1, 0, { 'b', 45000 } }, { PUT, 0, 0, { 'd', 7000 } }, { CUT, 1, 0, { 'b', 1000 } },
    { PUT, 3, 0, { 'e', 30000 } },  { RENAME, 2, 4, { 0 } },       { RENAME, 0, 4, { 0 } },
    { FILL_FOLDER, 0, 0, { 0 } },   { RENAME, 3, 1, { 0 } },       { PUT, 2, 0, { 'f', 9000 } },
    { REMOVE, 1, 0, { 0 } },        { PUT, 0, 0, { 'g', 40000 } }, { REMOVE_OPEN, 0, 0, { 0 } },
    { PUT, 3, 0, { 'h', 12345 } },   { REPLACE, 3, 0, { 'i', 40000 } },
    { REPLACE, 3, 0, { 'j', 500 } }, { REPLACE, 4, 0, { 'k', 20000 } },
    { REPLACE, 4, 0, { 'l', 3000 } },
};
#define STEPS (int)(sizeof steps / sizeof steps[0])

static Content expected[STEPS + 1][NAMES]; /* before the first step, and after each */
static unsigned finished_at[STEPS];        /* the writes until then, or 0 if it wasn't finished */

static void write_letters(File *file, uint64_t from, Content c)
{
    static char data[50000];
    size_t written;

    memset(data, c.letter, sizeof data);
    CHECK(file_write(file, from, data, c.size - from, &written) == OK && written == c.size - from);
}

static void replace_letters(File *file, Content c)
{
    static char data[50000];

    memset(data, c.letter, sizeof data);
    CHECK(file_replace(file, data, c.size) == OK);
}

static void do_step(FileTree *v, const Step *s, const Content *before, Content *after)
{
    char path[60];
    File *file;

    switch (s->what) {
    case PUT:
        CHECK(tree_open(v, names[s->name], OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) == OK);
        write_letters(file, 0, s->content);
        CHECK(file_close(file) == OK);
        after[s->name] = s->content;
        break;
    case REPLACE:
        CHECK(tree_open(v, names[s->name], OPEN_WRITE, &file) == OK);
        replace_letters(file, s->content);
        CHECK(file_close(file) == OK);
        after[s->name] = s->content;
        break;
    case APPEND:
    case CUT:
        CHECK(tree_open(v, names[s->name], OPEN_WRITE, &file) == OK);
        if (s->what == APPEND)
            write_letters(file, before[s->name].size, s->content);
        else
            CHECK(file_set_size(file, s->content.size) == OK);
        CHECK(file_close(file) == OK);
        after[s->name] = s->content;
        break;
    case RENAME:
        CHECK(tree_rename(v, names[s->name], names[s->to]) == OK);
        after[s->to] = before[s->name];
        after[s->name] = (Content){ 0 };
        break;
    case REMOVE:
        CHECK(tree_remove(v, names[s->name]) == OK);
        after[s->name] = (Content){ 0 };
        break;
    case REMOVE_OPEN:
        CHECK(tree_open(v, names[s->name], OPEN_READ, &file) == OK);
        CHECK(tree_remove(v, names[s->name]) == OK && file_close(file) == OK);
        after[s->name] = (Content){ 0 };
        break;
    case FILL_FOLDER: /* until it needs more clusters */
        for (int i = 0; i < 25; i++) {
            snprintf(path, sizeof path, "folder/one more name in this folder %d", i);
            CHECK(tree_create_folder(v, path) == OK);
        }
        break;
    }
}

/* So that a cluster that wasn't emptied shows. */
static void fill_with_rubbish(FileTree *fat)
{
    static char data[100000];
    size_t written;
    File *file;

    for (size_t i = 0; i < sizeof data; i++)
        data[i] = "RUBBISH "[i % 8];
    CHECK(tree_open(fat, "rubbish", OPEN_WRITE | OPEN_NEW, &file) == OK);
    for (int i = 0; i < 6; i++)
        CHECK(file_append(file, data, sizeof data, &written) == OK && written == sizeof data);
    CHECK(file_close(file) == OK && tree_remove(fat, "rubbish") == OK);
}

static void record(void)
{
    FileTree *fat, *v;

    image_open(&image, "card.img");
    CHECK(fat_mount(&image.sectors, &fat) == OK);
    fill_with_rubbish(fat);
    CHECK(tree_create_folder(fat, "folder") == OK);
    CHECK(fat_finish(fat) == OK && fat_unmount(fat) == OK); /* the next one starts from there */
    run("cp --sparse=always card.img cut.img");

    image.sectors.write = record_write;
    image.sectors.flush = record_flush;
    CHECK(fat_mount(&image.sectors, &fat) == OK);
    CHECK(files_mount(fat, "sd", fat_remove_left, false, &v) == OK);
    for (step = 0; step < STEPS; step++) {
        memcpy(expected[step + 1], expected[step], sizeof expected[0]);
        do_step(v, &steps[step], expected[step], expected[step + 1]);
        if (step % 3 == 2 || step == STEPS - 1) {
            CHECK(fat_finish(fat) == OK && !fat_is_unsaved(fat) && !fat_needs_repair(fat));
            finished_at[step] = write_count;
        }
    }
    CHECK(files_unmount(v) == OK && fat_unmount(fat) == OK);
    image_close(&image);
}

/* ---- Cutting ---- */

/* The cut card, whose own writes stay in memory. */
static struct {
    uint64_t sector;
    uint8_t data[SECTOR_SIZE];
} changed[1000];
static unsigned changed_count;

static Error read_cut(Sectors *s, uint64_t sector, uint32_t count, void *to)
{
    Error e = image_read(s, sector, count, to);

    for (unsigned i = 0; i < changed_count; i++)
        if (changed[i].sector >= sector && changed[i].sector < sector + count)
            memcpy((uint8_t *)to + (changed[i].sector - sector) * SECTOR_SIZE, changed[i].data,
                   SECTOR_SIZE);
    return e;
}

static Error write_cut(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    (void)s;
    for (uint32_t n = 0; n < count; n++) {
        unsigned i = 0;

        while (i < changed_count && changed[i].sector != sector + n)
            i++;
        CHECK(i < sizeof changed / sizeof changed[0]);
        changed_count += i == changed_count;
        changed[i].sector = sector + n;
        memcpy(changed[i].data, (const uint8_t *)from + n * SECTOR_SIZE, SECTOR_SIZE);
    }
    return OK;
}

static bool has_content(FileTree *v, const char *path, Content c)
{
    static char data[50001];
    size_t got = 0;
    File *file;

    if (!c.letter)
        return tree_look(v, path) == ERROR_FILE_NOT_FOUND;
    if (tree_open(v, path, OPEN_READ, &file) != OK)
        return false;
    bool same = file_read(file, 0, data, sizeof data, &got) == OK && got == c.size;
    for (size_t i = 0; i < got; i++)
        same &= data[i] == c.letter;
    return file_close(file) == OK && same;
}

/* What fsck says, as patterns of grep. When only the mark is on or half written: */
#define MARK_ONLY                                                                             \
    "Dirty bit is set\nremoving dirty bit\nFATs differ\nUsing first FAT\n^fsck.fat\n"          \
    "^Leaving filesystem\n^cut.img: .* clusters$\n^$"
/* Lost space, also when a file has more of it than it needs. A long name may lose its short one,
 * and then nobody sees it. On exFAT, a name that takes two sectors may have only one: that name
 * can't be read, which here only happens to new ones. The names of files are only said, before what is wrong with them. */
#define LOST_SPACE                                                                            \
    MARK_ONLY "\nReclaimed .* unused cluster\nFree cluster summary wrong\nAuto-correcting\n"  \
    "cluster chain length is >\nTruncating file\nOrphaned long file name\nAuto-deleting\n"   \
    "^/\n^exfatprogs\nmore clusters are allocated\n"                                          \
    "checksum .* of a file is wrong\nunknown entry type\n^cut.img: corrupted\n^cut.img: files corrupted"
/* In the table of FAT12 the number of a cluster may be in two sectors, and a cut writes half of it.
 * Here only to clusters that no file has yet: what is in the files is checked too. */
#define HALF_NUMBER "\n^Cluster .* out of range"
#define TWO_NAMES                                                                             \
    "share clusters\nTruncating second\ncluster chain length is 0\n"                           \
    "cluster is already allocated for the other file"

static const char *fsck_command;
static const char *format_name;

/* 0: right, but for the mark. 1: lost space at most. 2: a file with two names. 3: worse. */
static int check_tables(void)
{
    char command[1500];

    snprintf(command, sizeof command,
             "cd %s && export PATH=$PATH:/usr/sbin:/sbin LC_ALL=C; %s cut.img >found 2>&1 && exit 0;"
             "grep -v -f mark found >/dev/null || exit 0; grep -v -f allowed found >worse || exit 1;"
             "grep -v -f shared worse >/dev/null || exit 2; exit 3", folder, fsck_command);
    int status = system(command);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 3;
}

static unsigned both_names; /* how many cuts left a file with two names */

static void fail(unsigned cut, bool in_order, const char *what)
{
    char line[200];

    snprintf(line, sizeof line, "%s: cut after write %u (step %d)%s: %s\n", format_name, cut,
             cut ? writes[cut - 1].step : 0, in_order ? "" : ", some writes missing", what);
    test_print(line);
    snprintf(line, sizeof line, "cat %s/worse", folder);
    if (strcmp(what, "fsck") == 0 && system(line) != 0)
        test_print("no output\n");
    CHECK(false);
}

/* The files of a step that takes a name away, cut at any place in it. */
static void check_removed_or_renamed(unsigned cut, bool in_order, FileTree *v, int now)
{
    const Step *s = &steps[now];

    if (s->what == REMOVE_OPEN) {
        if (!has_content(v, names[s->name], expected[now][s->name]) &&
            !has_content(v, names[s->name], (Content){ 0 }))
            fail(cut, in_order, "the removed file is damaged");
    } else if (s->what == RENAME) {
        Content moved = expected[now][s->name], old = expected[now][s->to], none = { 0 };
        bool at_from = has_content(v, names[s->name], moved);
        bool at_to = has_content(v, names[s->to], moved);

        if (!at_from && !at_to)
            fail(cut, in_order, "the renamed file is lost");
        if (!at_from && !has_content(v, names[s->name], none))
            fail(cut, in_order, "the old name is damaged");
        if (!at_to && !has_content(v, names[s->to], old) && !has_content(v, names[s->to], none))
            fail(cut, in_order, "the new name is damaged");
    }
}

static void check_cut(unsigned cut, bool in_order)
{
    int now = cut < write_count ? writes[cut].step : STEPS - 1;
    bool is_rename = steps[now].what == RENAME || steps[now].what == REMOVE_OPEN;
    int state = check_tables();
    FileTree *fat, *v;

    both_names += state == 2;
    if (state == 3 || (state == 2 && !is_rename))
        fail(cut, in_order, "fsck");
    image_open(&image, "cut.img");
    image.sectors.read = read_cut;
    image.sectors.write = write_cut;
    changed_count = 0;
    if (fat_mount(&image.sectors, &fat) != OK) {
        fail(cut, in_order, "can't be mounted");
    } else {
        TreeInfo info;

        CHECK(tree_info(fat, &info) == OK);
        if (!fat_needs_repair(fat) && state != 0 && strcmp(info.format, "FAT12") != 0)
            fail(cut, in_order, "it has no mark");
        for (int i = 0; i < STEPS; i++)
            if (cut == finished_at[i] && in_order && (fat_needs_repair(fat) || state != 0))
                fail(cut, in_order, "it should be finished");
        uint64_t free_before = info.free;
        CHECK(files_mount(fat, "sd", fat_remove_left, false, &v) == OK);
        /* Another name may lead to what was in .removed, so its space stays in use. */
        CHECK(tree_info(v, &info) == OK);
        if ((fat_needs_repair(fat) || strcmp(info.format, "FAT12") == 0) &&
            info.free != free_before)
            fail(cut, in_order, "space was freed");
        check_removed_or_renamed(cut, in_order, v, now);
        if (steps[now].what == REPLACE &&
            !has_content(v, names[steps[now].name], expected[now][steps[now].name]) &&
            !has_content(v, names[steps[now].name], steps[now].content))
            fail(cut, in_order, "neither the old contents nor the new ones");
        for (int i = 0; i < NAMES; i++)
            if (memcmp(&expected[now][i], &expected[now + 1][i], sizeof(Content)) == 0 &&
                !has_content(v, names[i], expected[now][i]))
                fail(cut, in_order, names[i]);
        CHECK(files_unmount(v) == OK && fat_unmount(fat) == OK);
    }
    image_close(&image);
}

static void put_sectors(int fd, const Write *w, const uint8_t *data)
{
    size_t size = w->count * SECTOR_SIZE;

    CHECK(pwrite(fd, data, size, (off_t)(w->sector * SECTOR_SIZE)) == (ssize_t)size);
}

/* Checks the card with the writes from `flushed` to `cut`, all or only some, and takes them back:
 * cut.img always has what was flushed. */
static void check_with(int fd, unsigned flushed, unsigned cut, bool all)
{
    static uint8_t *before[MAX_WRITES];

    for (unsigned i = flushed; i < cut; i++) {
        size_t size = writes[i].count * SECTOR_SIZE;

        before[i] = NULL;
        if (!all && rand() % 2)
            continue;
        before[i] = malloc(size);
        CHECK(pread(fd, before[i], size, (off_t)(writes[i].sector * SECTOR_SIZE)) ==
              (ssize_t)size);
        put_sectors(fd, &writes[i], writes[i].data);
    }
    check_cut(cut, all);
    for (unsigned i = cut; i-- > flushed;)
        if (before[i]) {
            put_sectors(fd, &writes[i], before[i]);
            free(before[i]);
        }
}

static void cut_everywhere(void)
{
    char path[100];
    unsigned every = write_count / MAX_CUTS + 1, flushed = 0;

    snprintf(path, sizeof path, "%s/cut.img", folder);
    int fd = open(path, O_RDWR);
    CHECK(fd >= 0);
    for (unsigned cut = 0; cut <= write_count; cut++) {
        /* Each place in the steps that promise the most. */
        bool always = cut < write_count && steps[writes[cut].step].what == REPLACE;

        if (cut > 0 && !writes[cut - 1].count) {
            for (; flushed < cut; flushed++)
                if (writes[flushed].count)
                    put_sectors(fd, &writes[flushed], writes[flushed].data);
        }
        for (int i = 0; i < STEPS; i++)
            always |= cut == finished_at[i];
        if (always || cut % every == 0)
            check_with(fd, flushed, cut, true);
        if (cut - flushed > 1 && (always || cut % every == 0))
            check_with(fd, flushed, cut, false);
    }
    close(fd);
}

static void write_patterns(const char *name, const char *patterns)
{
    char path[100];

    snprintf(path, sizeof path, "%s/%s", folder, name);
    int fd = open(path, O_WRONLY | O_CREAT, 0600);
    CHECK(fd >= 0 && write(fd, patterns, strlen(patterns)) == (ssize_t)strlen(patterns));
    close(fd);
}

static void test_format(const char *size, const char *make, const char *fsck)
{
    char line[200];

    format_name = make;
    fsck_command = fsck;
    images_begin();
    run("truncate -s %s card.img && %s card.img", size, make);
    write_patterns("mark", MARK_ONLY);
    write_patterns("allowed", strstr(make, "-F 12") ? LOST_SPACE HALF_NUMBER : LOST_SPACE);
    write_patterns("shared", TWO_NAMES);
    record();
    snprintf(line, sizeof line, "%s: %u writes and flushes\n", make, write_count);
    test_print(line);
    cut_everywhere();
    snprintf(line, sizeof line, "%s: %u cuts left two names\n", make, both_names);
    test_print(line);
    images_end();
}

void kernel_main(void)
{
    static const char *const formats[][3] = {
        { "1M", "mkfs.fat -F 12 -s 1", "fsck.fat -n" },
        { "8M", "mkfs.fat -F 16 -s 1", "fsck.fat -n" },
        { "36M", "mkfs.fat -F 32 -s 1", "fsck.fat -n" },
        { "4M", "mkfs.exfat -c 512", "fsck.exfat -n" },
    };
    int status;

    dates_init();
    for (int i = 0; i < 4; i++)
        if (fork() == 0) {
            test_format(formats[i][0], formats[i][1], formats[i][2]);
            _exit(atomic_load(&test_failures) != 0);
        }
    for (int i = 0; i < 4; i++)
        CHECK(wait(&status) > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    test_end();
}
