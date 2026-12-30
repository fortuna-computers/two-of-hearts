#include "input/events.h"

#include <string.h>

#include "log.h"
#include "resolver.h"
#include "resolver/folder.h"

/* ---- The queue. All with the lock ---- */

static bool is_full(const Events *e)
{
    return e->queue.count == EVENTS_QUEUE;
}

static void empty_queue(Events *e)
{
    while (queue_take(&e->queue, NULL))
        ;
}

static void begin_round(Events *e)
{
    if (++e->round == 0)
        e->round = 1;
}

static void add(Events *e, const Message *message)
{
    queue_add(&e->queue, message);
    resolver_ready(&e->reader);
}

static bool is_press(const Message *message)
{
    return message->sign == '+' && (message->kind == MESSAGE_KEY || message->kind == MESSAGE_BUTTON);
}

static bool is_release(const Message *message)
{
    return message->sign == '-' && (message->kind == MESSAGE_KEY || message->kind == MESSAGE_BUTTON);
}

static EventsKey key_of(const Message *press)
{
    EventsKey key = { .kind = press->kind };

    memcpy(key.name, press->name, sizeof key.name);
    if (press->kind == MESSAGE_KEY)
        key.character = press->character;
    return key;
}

static Message release_of(const EventsKey *key)
{
    Message release = { .kind = key->kind, .sign = '-' };

    memcpy(release.name, key->name, sizeof release.name);
    if (key->kind == MESSAGE_KEY)
        release.character = key->character;
    return release;
}

/* All that waits goes, and what the reader takes for held is released: one of the lost messages may have
 * done that, and a key would be held for ever. */
static void lose(Events *e)
{
    _Static_assert(EVENTS_DEVICES + EVENTS_WRITTEN <= EVENTS_QUEUE, "all the releases fit");

    empty_queue(e);
    e->lost = true;
    e->losses++;
    begin_round(e);
    for (size_t i = 0; i < e->told_count; i++) {
        Message release = release_of(&e->told[i]);
        add(e, &release);
    }
    resolver_ready(&e->reader);
    resolver_ready(&e->writer);
}

/* The last message that waits becomes both, so that a mouse that moves all the time doesn't fill the queue.
 * False: they don't go together. */
static bool join(Events *e, const Message *message)
{
    Message *last = queue_last(&e->queue);

    if (!last || last->kind != message->kind)
        return false;
    if (message->kind == MESSAGE_PLACE) {
        *last = *message;
        return true;
    }
    if (message->kind != MESSAGE_MOVE)
        return false;
    int x = last->x + message->x, y = last->y + message->y;
    if (x < -MOUSE_MOST || x > MOUSE_MOST || y < -MOUSE_MOST || y > MOUSE_MOST)
        return false;
    last->x = (int16_t)x;
    last->y = (int16_t)y;
    return true;
}

/* Returns the round in which the reader is told, or 0. A message without room is lost with the others. */
static unsigned put(Events *e, const Message *message)
{
    if (!e->in_use)
        return 0;
    if (join(e, message))
        return e->round;
    if (is_full(e)) {
        lose(e);
        return 0;
    }
    add(e, message);
    return e->round;
}

/* Gives back the lock, and says in the log what was lost since then. */
static void unlock_and_log(Events *e, unsigned losses_before)
{
    bool lost = e->losses != losses_before;

    unlock(e->lock);
    if (lost)
        log_error("input", "the reader of the %s is too slow: events were lost", e->name);
}

/* ---- From the devices ---- */

unsigned events_press(Events *e, const Message *press)
{
    lock(e->lock);
    unsigned losses = e->losses;
    unsigned round = put(e, press);
    unlock_and_log(e, losses);
    return round;
}

void events_release(Events *e, const Message *release, unsigned round)
{
    lock(e->lock);
    unsigned losses = e->losses;
    if (round == e->round)
        put(e, release);
    unlock_and_log(e, losses);
}

void events_send(Events *e, const Message *message)
{
    events_press(e, message); /* the round only matters to what is held */
}

bool events_repeat(Events *e, const Message *repeat, unsigned round)
{
    lock(e->lock);
    bool known = e->in_use && round == e->round;
    if (known && e->queue.count == 0 && !e->lost)
        add(e, repeat);
    unlock(e->lock);
    return known;
}

/* ---- The reader ---- */

static Events *of_reader(Resource *resource)
{
    return (Events *)((char *)resource - offsetof(Events, reader));
}

/* Keeps what the reader takes for held. With the lock. */
static void note_told(Events *e, const Message *message)
{
    const size_t most = sizeof e->told / sizeof e->told[0];
    size_t i = 0;

    if (is_press(message) && e->told_count < most) {
        e->told[e->told_count++] = key_of(message);
    } else if (is_release(message)) {
        while (i < e->told_count && strcmp(e->told[i].name, message->name) != 0)
            i++;
        if (i < e->told_count) {
            e->told_count--;
            memmove(&e->told[i], &e->told[i + 1], (e->told_count - i) * sizeof e->told[0]);
        }
    }
}

/* With the lock. */
static Error read_locked(Events *e, void *to, size_t size, size_t *got)
{
    char text[MESSAGE_SIZE];
    Message message;

    if (e->lost) {
        if (to) /* or else it is only a question */
            e->lost = false;
        return ERROR_STREAM_LOST;
    }
    if (e->queue.count == 0)
        return ERROR_NOTHING_NOW;
    if (!to)
        return OK;
    *got = message_write(&e->messages[e->queue.first], text);
    if (*got > size)
        return ERROR_STREAM_MESSAGE_TOO_LONG;
    memcpy(to, text, *got);
    if (is_full(e))
        resolver_ready(&e->writer);
    queue_take(&e->queue, &message);
    note_told(e, &message);
    return OK;
}

static Error read_events(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                         char *sender)
{
    Events *e = of_reader(resource);

    (void)position;
    (void)sender;
    lock(e->lock);
    Error error = read_locked(e, to, size, got);
    unlock(e->lock);
    return error;
}

/* With the lock. */
static void start_again(Events *e, bool in_use)
{
    empty_queue(e);
    e->in_use = in_use;
    e->lost = false;
    e->told_count = 0;
    begin_round(e);
}

static Error open_reader(Events *e)
{
    lock(e->lock);
    bool taken = e->in_use;
    if (!taken)
        start_again(e, true);
    unlock(e->lock);
    return taken ? ERROR_IN_USE : OK;
}

static void close_reader(Resource *resource)
{
    Events *e = of_reader(resource);

    lock(e->lock);
    start_again(e, false);
    resolver_ready(&e->writer); /* it needs no room any more */
    unlock(e->lock);
}

/* ---- Those who write ---- */

static Events *of_writer(Resource *resource)
{
    return (Events *)((char *)resource - offsetof(Events, writer));
}

/* The last one with this name, or written_count. With the lock. */
static size_t find_written(const Events *e, const char *name)
{
    for (size_t i = e->written_count; i-- > 0;)
        if (strcmp(e->written[i].key.name, name) == 0)
            return i;
    return e->written_count;
}

/* Returns the round in which its press was told. With the lock. */
static unsigned forget_written(Events *e, size_t i)
{
    unsigned round = e->written[i].round;

    e->written_count--;
    memmove(&e->written[i], &e->written[i + 1], (e->written_count - i) * sizeof e->written[0]);
    return round;
}

/* With the lock. It has room, or needs none. */
static void write_message(Events *e, const Message *message)
{
    if (is_release(message)) {
        size_t i = find_written(e, message->name);

        /* One that was never pressed here goes as it is. */
        if (i < e->written_count && forget_written(e, i) != e->round)
            return;
    }
    unsigned round = put(e, message);
    if (is_press(message)) {
        size_t i = e->written_count++;

        e->written[i].key = key_of(message);
        e->written[i].round = round;
    }
}

static Error write_events(Resource *resource, const void *from, size_t size, size_t *written)
{
    Events *e = of_writer(resource);
    Message message = { 0 };
    Error error = from ? e->read_text(from, size, &message) : OK;

    if (error != OK)
        return error;
    lock(e->lock);
    if (is_press(&message) && e->written_count == EVENTS_WRITTEN) {
        error = ERROR_BAD_REQUEST;
    } else if (from && e->in_use && join(e, &message)) {
        *written = size;
    } else if (e->in_use && is_full(e)) {
        error = ERROR_NOTHING_NOW;
    } else if (from) {
        write_message(e, &message);
        *written = size;
    }
    unlock(e->lock);
    return error;
}

/* The last of them closed: what they still hold is released. This can't wait for room. */
static void close_writer(Resource *resource)
{
    Events *e = of_writer(resource);

    lock(e->lock);
    unsigned losses = e->losses;
    while (e->written_count > 0) {
        Message release = release_of(&e->written[e->written_count - 1].key);

        if (forget_written(e, e->written_count - 1) == e->round)
            put(e, &release);
    }
    unlock_and_log(e, losses);
}

/* ---- The folder ---- */

typedef enum { STREAM, SETTINGS, FILES } File;
static const struct {
    const char *name;
    Details details;
} files[FILES] = {
    [STREAM] = { "events", { .type = RESOURCE_STREAM } },
    [SETTINGS] = { "settings", { .type = RESOURCE_DATABASE } },
};

/* The one whose name the path begins with, and in *after what follows it; or FILES. */
static File find_file(const char *path, const char **after)
{
    size_t length = strcspn(path, "/");
    int i = 0;

    *after = path + length;
    while (i < FILES && (length != strlen(files[i].name) || memcmp(path, files[i].name, length) != 0))
        i++;
    return (File)i;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    const char *after;
    File file = find_file(inside, &after);
    Error e = OK;

    (void)resource;
    if (*inside)
        return file < FILES && !*after ? folder_list_fields(&files[file].details, names) : ERROR_NOT_FOUND;
    for (int i = 0; i < FILES && e == OK; i++)
        e = names_add(names, files[i].name, &files[i].details);
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    const char *after;
    File file = find_file(key, &after);

    (void)resource;
    if (file == FILES)
        return ERROR_NOT_FOUND;
    return folder_get(&files[file].details, NULL, *after ? after + 1 : "", value);
}

Error events_open(void *instance, const char *inside, unsigned how, Resource **resource)
{
    Events *e = instance;
    const char *after;
    File file = find_file(inside, &after);

    if (*inside && file == FILES)
        return ERROR_FILE_NOT_FOUND;
    if (*after)
        return ERROR_FILE_NOT_FOLDER;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    *resource = !*inside           ? &e->folder
                : file == SETTINGS ? e->settings
                : how & OPEN_WRITE ? &e->writer
                                   : &e->reader;
    return *resource == &e->reader ? open_reader(e) : OK;
}

void events_init(Events *e, const char *name, EventsRead *read_text, Lock *lock, Resource *settings)
{
    *e = (Events){
        .name = name,
        .read_text = read_text,
        .lock = lock,
        .settings = settings,
        .folder = { .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder },
        .reader = { .type = RESOURCE_STREAM, .read = read_events, .close = close_reader },
        .writer = { .type = RESOURCE_STREAM, .write = write_events, .close = close_writer },
        .round = 1,
    };
    queue_init(&e->queue, e->messages, sizeof e->messages[0], EVENTS_QUEUE);
}
