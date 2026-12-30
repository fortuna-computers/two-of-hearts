#include "fs/raw-card.h"

#include <string.h>

#define PIECE_SECTORS (64 * 1024 / SECTOR_SIZE) /* read at once; then the files get their turn */

/* One of the three resources. */
typedef struct {
    Resource resource; /* first: the resolver gives it back */
    RawCard *raw;
} RawResource;

struct RawCard {
    RawPlace place;
    RawResource folder, data, settings;
    Card card;      /* of its own, beside the one of the mounting. Without a place until it was opened */
    DiskInfo info;  /* of that card */
};

static RawCard *raw_card_of(Resource *r)
{
    return ((RawResource *)r)->raw;
}

/* ---- The card ---- */

static bool is_in(const RawCard *c)
{
    lock(&fs_lock);
    bool in = c->card.place && card_is_in(&c->card);
    unlock(&fs_lock);
    return in;
}

/* Opens the card, unless it is open. A card that came since the resolver was told is another one, and
 * what is still open of the old one must not reach it. */
static Error open_card(RawCard *c)
{
    char problem[100]; /* the mounting logs it */
    Card card;
    Error e = OK;

    lock(c->place.lock);
    if (!is_in(c)) {
        e = card_open(&card, c->place.place, problem, sizeof problem);
        lock(&fs_lock);
        if (e == OK && (!card_is_in(&card) || card.number != c->place.number))
            e = ERROR_GONE;
        if (e == OK) {
            c->card = card;
            c->info = c->place.place->info;
        }
        unlock(&fs_lock);
    }
    unlock(c->place.lock);
    return e;
}

static uint64_t size_of(const RawCard *c)
{
    return c->info.sectors * SECTOR_SIZE;
}

/* ---- data ---- */

/* Whole sectors go straight to `to`. A part of one goes through *sector, which is taken when needed. */
static Error read_piece(RawCard *c, uint64_t position, uint8_t *to, size_t size, uint8_t **sector,
                        size_t *got)
{
    size_t before = position % SECTOR_SIZE, count = size / SECTOR_SIZE;
    bool whole = before == 0 && count > 0;

    if (count > PIECE_SECTORS)
        count = PIECE_SECTORS;
    if (!whole && !*sector && !(*sector = mem_alloc(SECTOR_SIZE)))
        return ERROR_NO_MEMORY;
    lock(c->place.lock);
    Error e = c->card.sectors.read(&c->card.sectors, position / SECTOR_SIZE,
                                   whole ? (uint32_t)count : 1, whole ? to : *sector);
    unlock(c->place.lock);
    if (e != OK)
        return e;
    *got = whole ? count * SECTOR_SIZE : SECTOR_SIZE - before;
    if (*got > size)
        *got = size;
    if (!whole)
        memcpy(to, *sector + before, *got);
    return OK;
}

static Error read_data(Resource *r, uint64_t position, void *to, size_t size, size_t *got)
{
    RawCard *c = raw_card_of(r);
    uint64_t end = size_of(c);
    uint8_t *sector = NULL;
    Error e = is_in(c) ? OK : ERROR_GONE;

    *got = 0;
    if (position >= end)
        size = 0;
    else if (size > end - position)
        size = (size_t)(end - position);
    while (e == OK && *got < size) {
        size_t piece = 0;

        e = read_piece(c, position + *got, (uint8_t *)to + *got, size - *got, &sector, &piece);
        *got += piece;
        if (piece == PIECE_SECTORS * SECTOR_SIZE && *got < size)
            thread_sleep(1); /* or on the Nano this thread takes the lock again before who waits for it */
    }
    mem_free(sector);
    return e != OK && !is_in(c) ? ERROR_GONE : e;
}

static Error get_size(Resource *r, uint64_t *size)
{
    *size = size_of(raw_card_of(r));
    return is_in(raw_card_of(r)) ? OK : ERROR_GONE;
}

/* ---- settings ---- */

static Error list_settings(Resource *r, const char *inside, Names *names)
{
    RawCard *c = raw_card_of(r);
    static const char keys[][16] = { "name", "maker", "serial_number", "size", "read_only" };
    Error e = *inside ? ERROR_NOT_FOUND : OK;

    for (size_t i = 0; i < sizeof keys / sizeof keys[0] && e == OK; i++)
        e = names_add(names, keys[i], NULL);
    if (e == OK && c->place.free_space(c->place.instance, NULL) == OK)
        e = names_add(names, "free", NULL);
    return is_in(c) ? e : ERROR_GONE;
}

static Error give_size(DbValue *value, uint64_t size)
{
    value->type = DB_INT;
    value->integer = (int64_t)size;
    return OK;
}

static Error get_free(RawCard *c, DbValue *value)
{
    uint64_t free;
    Error e = c->place.free_space(c->place.instance, &free);

    return e == OK ? give_size(value, free) : e;
}

static Error find_setting(RawCard *c, const char *key, DbValue *value)
{
    const DiskInfo *info = &c->info;

    if (strcmp(key, "name") == 0)
        return db_value_set_text(value, info->name);
    if (strcmp(key, "maker") == 0)
        return db_value_set_text(value, info->maker);
    if (strcmp(key, "serial_number") == 0)
        return db_value_set_text(value, info->serial_number);
    if (strcmp(key, "size") == 0)
        return give_size(value, size_of(c));
    if (strcmp(key, "read_only") == 0) {
        value->type = DB_BOOL;
        value->boolean = info->read_only;
        return OK;
    }
    return strcmp(key, "free") == 0 ? get_free(c, value) : ERROR_NOT_FOUND;
}

static Error get_setting(Resource *r, const char *key, DbValue *value)
{
    RawCard *c = raw_card_of(r);
    Error e = find_setting(c, key, value);

    return is_in(c) ? e : ERROR_GONE; /* the free space may be of the next card */
}

/* ---- The folder ---- */

static Error list_folder(Resource *r, const char *inside, Names *names)
{
    RawCard *c = raw_card_of(r);
    Error e = *inside ? ERROR_NOT_FOUND : open_card(c);

    if (e == OK)
        e = names_add(names, "data", &(Details){ .type = RESOURCE_BLOCK, .size = size_of(c),
                                                 .read_only = true });
    if (e == OK)
        e = names_add(names, "settings", &(Details){ .type = RESOURCE_DATABASE });
    return e;
}

/* NULL without memory. */
static RawCard *make_raw_card(const RawPlace *place)
{
    RawCard *c = mem_alloc(sizeof *c);

    if (c)
        *c = (RawCard){
            .place = *place,
            .folder = { { .type = RESOURCE_FOLDER, .list = list_folder }, c },
            .data = { { .type = RESOURCE_BLOCK, .read_at = read_data, .size = get_size }, c },
            .settings = { { .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting }, c },
        };
    return c;
}

/* The resolver makes one call at a time for each place, so nobody else makes *raw. */
Error raw_card_open(RawCard **raw, const RawPlace *place, const char *inside, unsigned how,
                    Resource **resource)
{
    bool is_data = strcmp(inside, "data") == 0;

    if (*inside && !is_data && strcmp(inside, "settings") != 0)
        return ERROR_FILE_NOT_FOUND;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (is_data && (how & OPEN_WRITE))
        return ERROR_FILE_READ_ONLY;
    if (!*raw && !(*raw = make_raw_card(place)))
        return ERROR_NO_MEMORY;
    RawCard *c = *raw;
    lock(c->place.lock);
    c->place.number = place->number;
    unlock(c->place.lock);
    *resource = !*inside ? &c->folder.resource : is_data ? &c->data.resource : &c->settings.resource;
    return *inside ? open_card(c) : OK;
}
