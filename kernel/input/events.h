/* A stream of messages with one reader, which the devices of a type and any number of others write, and the
 * folder that it is in, with their settings beside it: /dev/keyboard and /dev/mouse.
 * Full description: doc/internals/input.md */
#ifndef INPUT_EVENTS_STREAM_H
#define INPUT_EVENTS_STREAM_H

#include <stdbool.h>
#include <stddef.h>

#include "input/message.h"
#include "platform.h"
#include "resolver/resource.h"
#include "utilities/queue.h"

#define EVENTS_QUEUE 64    /* messages that wait for the reader */
#define EVENTS_DEVICES 32  /* keys or buttons that all devices hold at once, at most */
#define EVENTS_WRITTEN 16  /* the same for those who write */

/* A key or button that is held, or that the reader takes for held. */
typedef struct {
    uint8_t kind; /* MessageKind */
    char name[KEY_NAME_SIZE];
    uint32_t character; /* of its press, which its release repeats */
} EventsKey;

/* What makes a Message of a text that somebody wrote, or refuses it. */
typedef Error EventsRead(const char *text, size_t size, Message *message);

typedef struct {
    const char *name; /* for the log: "keyboard" */
    EventsRead *read_text;
    Lock *lock;       /* covers all below but the resources; ready before it is used */
    /* Two, since a module can't tell who calls: one only reads, and the other only writes. */
    Resource folder, reader, writer;
    Resource *settings; /* the database beside the stream, which belongs to who made this. NULL: never opened */
    bool in_use;     /* there is a reader */
    bool lost;       /* it will be told so by its next read */
    unsigned losses; /* since the start */
    /* Another one at each open and at each loss, and never 0. The release of a key whose press was
     * told in an earlier round isn't sent: that reader never saw it, or takes it for released. */
    unsigned round;
    Queue queue;
    Message messages[EVENTS_QUEUE];
    /* What the reader takes for held, from what it has read. */
    EventsKey told[EVENTS_DEVICES + EVENTS_WRITTEN];
    size_t told_count;
    struct {
        EventsKey key;
        unsigned round;
    } written[EVENTS_WRITTEN]; /* pressed by those who write */
    size_t written_count;
} Events;

/* All else is zeros. */
void events_init(Events *events, const char *name, EventsRead *read_text, Lock *lock, Resource *settings);

/* For resolver_add, with the Events as the instance: a folder with "events" and "settings". */
Error events_open(void *instance, const char *inside, unsigned how, Resource **resource);

/* These are for the devices' messages, and take the lock. */

/* Returns the round in which the reader is told, or 0 if it isn't. */
unsigned events_press(Events *events, const Message *press);

/* round: what events_press returned. */
void events_release(Events *events, const Message *release, unsigned round);

/* What isn't held: the wheel and movements. A movement is added to the last message that waits, if that is one
 * too, and a position takes the place of another. */
void events_send(Events *events, const Message *message);

/* Sends nothing while another message waits. False: the reader doesn't know that the key is held. */
bool events_repeat(Events *events, const Message *repeat, unsigned round);

#endif
