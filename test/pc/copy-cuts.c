/* Power cuts during a move from one card to another. The cards are in memory that outlives the
 * process with the kernel, which ends at a write of the disk: once at each of them. The same again with disks that
 * lose what wasn't flushed, at each flush. Another kernel then looks at the cards: the file must be whole on
 * at least one, and never in part under its name. */
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>

#include "block.h"
#include "copy.h"
#include "database.h"

#include "../kernel/card-files.h"
#include "../kernel/memory-cards.h"
#include "ramdisk.h"
#include "resolver.h"

#define SECTORS 2000
#define SIZE 100000 /* some pieces, and not a whole number of them */
#define MAX_STEPS 1000

/* What both processes see. */
typedef struct {
    atomic_uint steps; /* writes, or flushes, since the move began */
    atomic_bool moving, moved;
    uint8_t data[2][SECTORS * 512];
} Shared;

static Shared *shared;
static unsigned last_step;    /* the power goes after it; 0: never */
static bool loses_unflushed; /* the cards' memory is this process's own, until a flush */

static void count_step(void)
{
    if (atomic_load(&shared->moving) && atomic_fetch_add(&shared->steps, 1) + 1 == last_step)
        raise(SIGKILL);
}

static Error write_until_cut(Device *d, uint64_t sector, uint32_t count, const void *from)
{
    Error e = write_memory(d, sector, count, from);

    if (!loses_unflushed)
        count_step();
    return e;
}

static Error flush_until_cut(Device *d)
{
    const Memory *c = d->driver_data;

    if (loses_unflushed) {
        memcpy(shared->data[c - cards], c->data, SECTORS * 512);
        count_step();
    }
    return OK;
}

static uint8_t byte_at(size_t position)
{
    return (uint8_t)(position * 7 + position / 251);
}

static void start_kernel(void)
{

    driver.write = write_until_cut;
    driver.flush = flush_until_cut;
    for (int i = 0; i < 2; i++) {
        uint8_t *data = shared->data[i];

        if (loses_unflushed) {
            data = mem_alloc(SECTORS * 512);
            memcpy(data, shared->data[i], SECTORS * 512);
        }
        cards[i] = (Memory){ .data = data, .sectors = SECTORS, .sector_size = 512,
                             .inserted_at_start = true };
    }
    resolver_init();
    fs_init();
    ramdisk_init();
    drivers_start(drivers);
    fs_start();
    for (int i = 0; i < 2; i++) {
        const char *path = i ? "/sd2" : "/sd";
        OpenResource *open = NULL;

        WAIT_SOON(resolver_open(path, OPEN_READ, &open) == OK);
        CHECK(open != NULL);
        resolver_close(open);
    }
}

static void save_card(const char *name)
{
    Part *part = part_find("fs");
    char answer[100];

    CHECK(part_action_run(part, part_action_find(part, "save"), &name, 1, answer, 100) == OK);
}

/* In a process of its own, which the cut ends. */
static void move(void)
{
    uint8_t *data = mem_alloc(SIZE);
    Block *file;

    for (size_t i = 0; i < SIZE; i++)
        data[i] = byte_at(i);
    start_kernel();
    CHECK(block_open("/sd/song.mp3", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(block_write(file, 0, data, SIZE, NULL) == OK && block_close(file) == OK);
    save_card("sd");
    atomic_store(&shared->moving, true);
    CHECK(files_move("/sd/song.mp3", "/sd2/song.mp3", false, NULL) == OK);
    save_card("sd");
    atomic_store(&shared->moved, true);
    drivers_stop();
}

/* False: it isn't there. */
static bool is_whole(const char *path)
{
    uint8_t *data = mem_alloc(SIZE + 1);
    size_t got = 0;
    Block *file;
    Error e = block_open(path, OPEN_READ, &file);

    CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
    if (e == OK) {
        CHECK(block_read(file, 0, data, SIZE + 1, &got) == OK && got == SIZE);
        for (size_t i = 0; i < got; i++)
            if (data[i] != byte_at(i)) {
                CHECK(data[i] == byte_at(i));
                break;
            }
        block_close(file);
    }
    mem_free(data);
    return e == OK;
}

static void look(void)
{
    start_kernel();
    bool at_from = is_whole("/sd/song.mp3"), at_to = is_whole("/sd2/song.mp3");
    CHECK(at_from || at_to);
    CHECK(!atomic_load(&shared->moved) || (at_to && !at_from));
    drivers_stop();
}

/* How it ended: 0, 1 if a check failed, or -1 if it was cut. */
static int run_apart(void (*what)(void))
{
    int status;
    pid_t child = fork();

    CHECK(child >= 0);
    if (child == 0) {
        what();
        test_end();
    }
    CHECK(waitpid(child, &status, 0) == child);
    return WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status) == SIGKILL ? -1 : 1;
}

static void empty_cards(void)
{
    for (int i = 0; i < 2; i++) {
        Memory card = { .data = shared->data[i], .sectors = SECTORS, .sector_size = 512 };

        format(&card, 1);
    }
    atomic_store(&shared->steps, 0);
    atomic_store(&shared->moving, false);
    atomic_store(&shared->moved, false);
}

static void cut_everywhere(void)
{
    const char *what = loses_unflushed ? "flush" : "write";
    char line[100];
    unsigned cut = 0;

    do {
        last_step = ++cut;
        empty_cards();
        int end = run_apart(move);
        last_step = 0;
        atomic_store(&shared->moving, false);
        if (end == 1 || run_apart(look) != 0) {
            snprintf(line, sizeof line, "failed: cut after %s %u\n", what, cut);
            test_print(line);
            CHECK(false);
        }
    } while (!atomic_load(&shared->moved) && cut < MAX_STEPS);
    CHECK(atomic_load(&shared->moved) && cut > 5);
    snprintf(line, sizeof line, "%u cuts after a %s\n", cut - 1, what);
    test_print(line);
}

void kernel_main(void)
{
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(shared != MAP_FAILED);
    cut_everywhere();
    loses_unflushed = true;
    cut_everywhere();
    test_end();
}
