/* How fast /net is over Wi-Fi. By hand, with test/nano/network-speed.py on the PC: make nano-speed ARGS=--net.
 * Serves the protocol that network-speed.c describes, but STALL and RELEASE, with streams as a program would. So the
 * difference between the two is what the module costs. */
#include "net-join.h"

#include <inttypes.h>

#include "esp_heap_caps.h"

#include "../../bringup/wifi/main/table.c"

#define COMMANDS "/net/tcp/server/5000"
#define DATA "/net/tcp/server/5001"
#define STACK 8192
#define SILENT_MS 15000 /* without a byte, or a visitor: a dead connection */
#define COMMAND_MS 60000
#define MAX_RUN_S 60
#define PATH_SIZE 120

static Stream *data_server, *client;

/* The next one's `data`, and the path of its `settings`. NULL if nobody comes in time. */
static Stream *accept_visitor(Stream *server, char settings[PATH_SIZE], uint32_t limit_ms)
{
    char message[PATH_SIZE], path[PATH_SIZE];
    size_t got;
    Stream *visitor = NULL;
    Error e = stream_read(server, message, sizeof message - 1, &got, limit_ms);

    if (e == OK) {
        message[got] = '\0';
        const char *folder = strchr(message, ' ') + 1;
        snprintf(path, sizeof path, "%.90s/data", folder);
        snprintf(settings, PATH_SIZE, "%.90s/settings", folder);
        e = stream_open(path, OPEN_WRITE, &visitor, 0);
    }
    if (e != OK)
        log_info("test", "no visitor: %s", error_text(e));
    return visitor;
}

/* Also shows it in the log. */
static void answer(const char *line)
{
    char text[96];
    int length = snprintf(text, sizeof text, "%s\n", line);

    log_info("test", "%s", line);
    CHECK(stream_write(client, text, (size_t)length, NULL, SILENT_MS) == OK);
}

/* ---- Data ---- */

typedef struct {
    Stream *data;
    uint64_t received, wrong;
    Error error;
    atomic_bool over;
} Receiving;

static void receive_all(void *arg)
{
    static uint8_t buffer[TABLE_PIECE];
    Receiving *r = arg;
    size_t got;

    while ((r->error = stream_read(r->data, buffer, sizeof buffer, &got, SILENT_MS)) == OK) {
        r->wrong += table_wrong(r->received, buffer, got);
        r->received += got;
    }
    atomic_store(&r->over, true);
}

static Error send_for(Stream *data, int seconds, uint64_t *sent)
{
    uint64_t start_us = time_now_us();
    Error e = OK;

    while (e == OK && since_ms(start_us) < (unsigned)seconds * 1000) {
        size_t written = 0;

        e = stream_write(data, table_at(*sent), TABLE_PIECE, &written, SILENT_MS);
        *sent += written;
    }
    return e;
}

static Error end_sending(const char *settings)
{
    Database *db;
    Error e = db_open(settings, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    e = db_set_bool(db, "sending", false);
    Error closed = db_close(db);
    return e == OK ? closed : e;
}

static void run(const char *way, int seconds)
{
    static Receiving receiving; /* the thread uses it */
    bool both = strcmp(way, "both") == 0;
    bool sends = both || strcmp(way, "send") == 0, receives = both || strcmp(way, "receive") == 0;
    uint64_t sent = 0;
    char line[96], settings[PATH_SIZE];
    Error e = OK;

    if (!(sends || receives) || seconds < 1 || seconds > MAX_RUN_S) {
        answer("FAILED RUN needs send, receive or both, and 1 to 60 seconds");
        return;
    }
    answer("GO");
    receiving = (Receiving){ .over = !receives, .error = ERROR_STREAM_END };
    receiving.data = accept_visitor(data_server, settings, SILENT_MS);
    if (!receiving.data) {
        answer("FAILED no data connection came");
        return;
    }

    if (receives)
        CHECK(thread_create("receive", receive_all, &receiving, STACK, PRIORITY_NORMAL));
    if (sends) {
        e = send_for(receiving.data, seconds, &sent);
        if (e == OK)
            e = end_sending(settings);
    }
    WAIT_SOON(atomic_load(&receiving.over));
    CHECK(atomic_load(&receiving.over));
    if (e == OK && receiving.error != ERROR_STREAM_END)
        e = receiving.error;
    CHECK(stream_close(receiving.data) == OK);
    if (e == OK)
        snprintf(line, sizeof line, "DONE %" PRIu64 " %" PRIu64 " %" PRIu64, sent, receiving.received,
                 receiving.wrong);
    else
        snprintf(line, sizeof line, "FAILED the data connection: %s", error_text(e));
    answer(line);
}

/* ---- Commands ---- */

/* False for the one that ends the test. */
static bool obey(const char *line)
{
    char way[8], text[64];
    int seconds;

    if (strcmp(line, "TABLE") == 0) {
        snprintf(text, sizeof text, "TABLE %08" PRIx32, table_crc());
        answer(text);
    } else if (sscanf(line, "RUN %7s %d", way, &seconds) == 2) {
        run(way, seconds);
    } else if (strcmp(line, "MEMORY") == 0) {
        multi_heap_info_t heap, dma;
        heap_caps_get_info(&heap, MALLOC_CAP_INTERNAL);
        heap_caps_get_info(&dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        snprintf(text, sizeof text, "MEMORY %zu %zu %zu", heap.total_free_bytes, heap.minimum_free_bytes,
                 dma.total_free_bytes);
        answer(text);
    } else if (strcmp(line, "END") == 0) {
        return false;
    } else {
        answer("FAILED unknown command");
    }
    return true;
}

static void obey_all(void)
{
    char line[64], c;
    size_t length = 0;

    for (;;) {
        Error e = stream_read(client, &c, 1, NULL, COMMAND_MS);

        CHECK(e == OK);
        if (e != OK)
            return; /* END comes before the PC leaves */
        if (c != '\n' && length < sizeof line - 1) {
            line[length++] = c;
            continue;
        }
        line[length] = '\0';
        length = 0;
        if (!obey(line))
            return;
    }
}

void kernel_main(void)
{
    Stream *commands;
    char settings[PATH_SIZE];

    if (!read_network()) {
        log_info("test", "there is no bringup/wifi/network.txt");
        CHECK(!"there is a network to join");
        test_end();
    }
    if (!table_make()) {
        CHECK(!"there is memory for the table");
        test_end();
    }
    start_net();
    join();
    CHECK(stream_open(COMMANDS, OPEN_READ, &commands, 0) == OK);
    CHECK(stream_open(DATA, OPEN_READ, &data_server, 0) == OK);
    log_info("test", "ADDRESS %s", text_at("/net/interfaces/wifi", "address"));
    client = accept_visitor(commands, settings, COMMAND_MS);
    CHECK(client);
    if (client) {
        obey_all();
        CHECK(stream_close(client) == OK);
    }
    CHECK(stream_close(data_server) == OK && stream_close(commands) == OK);
    end_net();
}
