#include "view.h"

#include <stdio.h>

#include "fs.h"
#include "kernel.h"
#include "ramdisk.h"
#include "resolver.h"
#include "rom.h"

#define CARDS 4 /* the names that fs has */

/* A name of fs, such as sd, once it was mounted: it keeps its Volume for ever. */
typedef struct {
    char path[12];
    Row row;
} Card;

static Row tmp = { .type = ROW_VOLUME }, rom = { .type = ROW_VOLUME };
static Card cards[CARDS]; /* only for the events, which come one at a time */

static Card *card_of(Volume *volume)
{
    for (Card *c = cards; c < cards + CARDS; c++) {
        if (!c->row.volume) {
            snprintf(c->path, sizeof c->path, "/%s", fs_name(volume));
            c->row = (Row){ .type = ROW_VOLUME, .volume = volume };
        }
        if (c->row.volume == volume)
            return c;
    }
    kernel_crash("view: fs has more than %d names", CARDS);
}

static void mounted_event(Volume *volume)
{
    Card *c = card_of(volume);

    resolver_add(c->path, &c->row);
}

static void unmounted_event(Volume *volume)
{
    resolver_remove(card_of(volume)->path);
}

static MountEvents mount_events = { mounted_event, unmounted_event };

void view_init(void)
{
    tmp.volume = ramdisk_volume();
    rom.volume = rom_volume();
    resolver_add("/tmp", &tmp);
    resolver_add("/rom", &rom);
    fs_register(&mount_events);
}
