/* The thread of the link, its part, and the pause. */
#include "pc-link.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <string.h>

#include "connection.h"
#include "kernel.h"
#include "log.h"
#include "platform_limits.h"
#include "requests.h"

#define PATIENCE_US 1000000 /* for the PC to be told something */
#define BUSY_US 100000      /* after the last bytes, how long it looks for more very often */
#define CTRL_BACKSLASH 0x1c

/* Only its thread uses these. */
static Connection *connection;
static uint8_t arrived[PC_LINK_READ_SIZE];
static uint64_t last_bytes_us; /* in either direction */
static bool pausing;           /* the connection was told to pause */

/* What was last logged of the connection. */
static struct {
    bool live;
    uint32_t id;
    ConnectionEnd end;
    uint32_t other_version;
} known;

static Lock link_lock; /* covers the values and the pause */
static struct {
    bool connected;
    unsigned requests, threads, answered, damaged, resent, missed;
} values;
static bool pause_wanted;
static bool paused; /* the PC was told, and the thread keeps off the link */

static atomic_bool prepared; /* by pc_link_init */
static _Atomic(Thread *) link_thread;
static atomic_bool restart_wanted, said_goodbye;

/* ---- The part ---- */

static Error run_restart(Part *part, const ValueData *arguments, char *answer, size_t size);

static const Value value_rows[] = {
    { "connected", VALUE_BOOL, &values.connected, .help = "a program on the PC is there" },
    { "requests", VALUE_UNSIGNED, &values.requests, .help = "open now, at most 32" },
    { "threads", VALUE_UNSIGNED, &values.threads,
      .help = "that carry out requests; more are created when all are busy" },
    { "answered", VALUE_UNSIGNED, &values.answered, .help = "requests since the start" },
    { "damaged", VALUE_UNSIGNED, &values.damaged, .help = "broken packets that arrived" },
    { "resent", VALUE_UNSIGNED, &values.resent, .help = "messages to the PC sent again" },
    { "missed", VALUE_UNSIGNED, &values.missed,
      .help = "times that a message of the PC was missing" },
    { 0 },
};

static const Action restart_row = {
    "restart", .help = "restarts the computer; the PC gets a goodbye, not an answer",
    .run = run_restart,
};

static Part part = { .name = "pc-link", .lock = &link_lock, .values = value_rows };

/* restart, and then the others. */
static const Action *join_actions(const Action *others)
{
    size_t count = 0;

    while (others && others[count].name)
        count++;
    Action *all = mem_alloc((count + 2) * sizeof *all);
    if (!all)
        kernel_crash("no memory for the actions of the PC link");
    all[0] = restart_row;
    if (count > 0)
        memcpy(all + 1, others, count * sizeof *all);
    all[count + 1] = (Action){ 0 };
    return all;
}

/* ---- The thread ---- */

static void wake_link(void)
{
    Thread *t = atomic_load(&link_thread);

    if (t)
        thread_wake(t);
}

/* Text from the PC is keys, and only this one means something while kshell is closed. */
static void take_text(void *context, const char *text, size_t size)
{
    (void)context;
    if (memchr(text, CTRL_BACKSLASH, size))
        kshell_ask();
}

static bool is_live(void)
{
    return connection->state == CONNECTION_OPEN || connection->state == CONNECTION_PAUSED;
}

/* The lock keeps kshell from reading at the same time: once it has asked for the pause, nothing
 * is read here. */
static size_t read_link(void)
{
    size_t size = 0;

    lock(&link_lock);
    pausing = pause_wanted;
    if (pausing) {
        connection_pause(connection); /* again does nothing */
    } else {
        connection_resume(connection, time_now_us());
        paused = false;
        size = link_read(arrived, sizeof arrived);
    }
    unlock(&link_lock);
    return size;
}

static void log_end(void)
{
    if (connection->end == CONNECTION_OTHER_VERSION)
        log_info("pc-link", "PC gone: another version (%" PRIu32 ")", connection->other_version);
    else
        log_info("pc-link", "PC gone: %s",
                 connection->end == CONNECTION_SAID_GOODBYE ? "said goodbye" : "silent");
}

static void notice_changes(void)
{
    bool live = is_live();

    if (live == known.live && connection->id == known.id && connection->end == known.end &&
        connection->other_version == known.other_version)
        return;
    if (known.live)
        requests_forget();
    known.live = live;
    known.id = connection->id;
    known.end = connection->end;
    known.other_version = connection->other_version;
    if (live)
        log_info("pc-link", "PC connected");
    else
        log_end();
}

static bool send_answer(const void *answer, size_t size)
{
    if (!connection_send(connection, answer, size))
        return false;
    lock(&link_lock);
    values.answered++;
    unlock(&link_lock);
    return true;
}

/* False if there is no room to say it now. */
static bool refuse(const void *message, Error error)
{
    AnswerStart answer = { .error = error };

    memcpy(&answer.number, message, sizeof answer.number);
    return send_answer(&answer, sizeof answer);
}

static void take_requests(void)
{
    const void *message;
    size_t size;

    while (connection_message(connection, &message, &size)) {
        Error e = OK;

        if (!is_live())
            ; /* nobody waits for the answer */
        else if (size < sizeof(RequestStart))
            log_error("pc-link", "a request of %zu bytes is too short", size);
        else
            e = requests_add(connection->id, message, size);
        if (e == ERROR_NOTHING_NOW || (e != OK && !refuse(message, e)))
            return; /* it waits there */
        connection_taken(connection);
    }
}

/* True if there was any. */
static bool write_packets(void)
{
    const void *packet;
    size_t size;
    bool any = false;

    while ((size = connection_next(connection, &packet, time_now_us())) > 0) {
        log_write_packet(packet, size);
        any = true;
    }
    return any;
}

static void update_values(void)
{
    unsigned requests = requests_open(), threads = requests_threads();

    lock(&link_lock);
    values.connected = is_live();
    values.requests = requests;
    values.threads = threads;
    values.damaged = connection->reader.damaged;
    values.resent = connection->resent;
    values.missed = connection->missed;
    unlock(&link_lock);
}

/* What was written before this includes the packet that tells the PC. */
static void confirm_pause(void)
{
    lock(&link_lock);
    paused = pausing;
    unlock(&link_lock);
}

static uint32_t time_to_sleep(uint64_t now_us)
{
    uint32_t most_ms = connection_wait_ms(connection, now_us);
    uint32_t ms = now_us - last_bytes_us < BUSY_US ? 1 : 10;

    lock(&link_lock);
    if (paused) /* nothing is read: whoever ends the pause wakes the thread */
        ms = most_ms;
    unlock(&link_lock);
    return ms < most_ms ? ms : most_ms;
}

static void run_link(void *arg)
{
    (void)arg;
    atomic_store(&link_thread, thread_self()); /* pc_link_start may not have done it yet */
    while (!atomic_load(&said_goodbye)) {
        size_t size = read_link();

        connection_received(connection, arrived, size, time_now_us());
        notice_changes();
        take_requests();
        requests_send(is_live() ? connection->id : 0, send_answer);
        update_values(); /* before the answers go out, so that the PC sees them in the values */

        bool closing = atomic_load(&restart_wanted);
        if (closing)
            connection_close(connection);
        bool wrote = write_packets();
        confirm_pause();
        if (closing)
            atomic_store(&said_goodbye, true);

        uint64_t now_us = time_now_us();
        if (size > 0 || wrote)
            last_bytes_us = now_us;
        if (size == 0)
            thread_sleep(time_to_sleep(now_us));
    }
    for (;;) /* the computer is about to restart; others may still wake this thread */
        thread_sleep(FOREVER);
}

/* ---- The rest ---- */

_Noreturn void pc_link_restart(bool empty)
{
    uint64_t start_us = time_now_us();

    atomic_store(&restart_wanted, true);
    wake_link();
    while (!atomic_load(&said_goodbye) && time_now_us() - start_us < PATIENCE_US)
        thread_sleep(1);
    if (empty)
        kernel_restart_empty();
    kernel_restart();
}

static Error run_restart(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    (void)p;
    (void)arguments;
    (void)answer;
    (void)size;
    pc_link_restart(false);
}

void pc_link_init(const Action *actions)
{
    lock_init(&link_lock);
    connection = mem_alloc(sizeof *connection);
    if (!connection)
        kernel_crash("no memory for the PC link");
    connection_init(connection, CONNECTION_BOARD, take_text, NULL);
    requests_init(wake_link);
    part.actions = join_actions(actions);
    part_register(&part);
    atomic_store(&prepared, true);
}

void pc_link_start(void)
{
    requests_start();
    Thread *t = thread_create("pc-link", run_link, NULL, PC_LINK_STACK_SIZE, PRIORITY_HIGH);
    if (!t)
        kernel_crash("cannot create the thread of the PC link");
    atomic_store(&link_thread, t);
}

void pc_link_add_to_proc(void)
{
    requests_add_to_proc();
}

static void set_pause(bool wanted)
{
    lock(&link_lock);
    pause_wanted = wanted;
    unlock(&link_lock);
    wake_link();
}

static bool is_paused(void)
{
    lock(&link_lock);
    bool answer = paused;
    unlock(&link_lock);
    return answer;
}

void pc_link_pause(void)
{
    uint64_t start_us = time_now_us();

    if (!atomic_load(&prepared))
        return;
    set_pause(true);
    while (atomic_load(&link_thread) && !is_paused() && time_now_us() - start_us < PATIENCE_US)
        thread_sleep(1);
}

void pc_link_resume(void)
{
    if (atomic_load(&prepared))
        set_pause(false);
}
