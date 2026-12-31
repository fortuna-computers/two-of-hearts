/* "wifi" and "ping". They only use what is in /net, as a program would. What waits for the network is done with
 * kshell_work, and shows a line meanwhile. Not after a crash. */
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "database.h"
#include "internal.h"
#include "monocypher.h"
#include "platform.h"
#include "resolver/db-key.h"
#include "stream.h"

#define KNOWN "/net/wifi/known"
#define NEARBY "/net/wifi/nearby"

#define NAME_BYTES 33     /* of a network, with the zero */
#define PASSWORD_MOST 63  /* bytes */
#define KEY_BYTES 80      /* a name, twice as long if all of it is "/", and a field */
#define ADDRESS_BYTES 48
#define NETWORKS_MOST 96  /* 64 nearby and 32 known */

#define LOOK_MS 100       /* between two looks at what changes */
#define SEARCH_MS 4000    /* enough for all the channels */
#define JOINING_MS 60000  /* over what the kernel takes to give up */

/* ---- What waits in kshell-work ---- */

/* "Joining home... 3 s. Esc cancels". The seconds stop at the limit: if the work goes on after it, it may be
 * stuck, and kshell asks about it. */
static struct {
    const char *action; /* "Joining " */
    const char *name;   /* or "" */
    uint64_t start_us;
    unsigned limit_ms;
} waiting;
static atomic_bool cancelled;

static void show_waiting(char *text, size_t size)
{
    uint64_t ms = (time_now_us() - waiting.start_us) / 1000;

    snprintf(text, size, "%s%s... %u s. Esc cancels", waiting.action, waiting.name,
             (unsigned)((ms < waiting.limit_ms ? ms : waiting.limit_ms) / 1000));
}

static void cancel(void)
{
    atomic_store(&cancelled, true);
}

static void work(void (*function)(void), const char *command, const char *action, const char *name,
                 unsigned limit_ms)
{
    static const KshellProgress progress = { show_waiting, cancel, .esc_cancels = true };

    waiting.action = action;
    waiting.name = name;
    waiting.limit_ms = limit_ms;
    waiting.start_us = time_now_us();
    atomic_store(&cancelled, false);
    kshell_work(function, command, &progress);
}

/* False: it was cancelled, or this time since the start of the work has passed. */
static bool wait_more(unsigned ms)
{
    if (atomic_load(&cancelled) || time_now_us() - waiting.start_us >= ms * UINT64_C(1000))
        return false;
    thread_sleep(LOOK_MS);
    return true;
}

/* ---- Of the networks ---- */

static void print_error(const char *what, Error e)
{
    kshell_print(COLOR_ERROR, "%s: %s\n", what, error_text(e));
}

static bool open_wifi(const char *path, unsigned how, Database **db)
{
    Error e = db_open(path, how, db, NULL, OPEN_LIMIT_MS);

    if (e == ERROR_FILE_NOT_FOUND)
        kshell_print(COLOR_ERROR, "there is no Wi-Fi\n");
    else if (e != OK)
        print_error(path, e);
    return e == OK;
}

/* Prints why not. */
static bool radio_is_on(KshellColor color)
{
    Database *settings;
    bool on = false;

    if (!open_wifi("/net/wifi/settings", OPEN_READ, &settings))
        return false;
    db_get_bool(settings, "on", &on);
    db_abandon(settings);
    if (!on)
        kshell_print(color, "Wi-Fi is off: set net.wifi_on yes\n");
    return on;
}

static bool name_is_right(const char *name)
{
    size_t size = strlen(name);

    if (size > 0 && size < NAME_BYTES)
        return true;
    kshell_print(COLOR_ERROR, "the name of a network has 1 to %d bytes\n", NAME_BYTES - 1);
    return false;
}

/* field: "" for the network itself, or "/state". */
static const char *key_of(const char *name, const char *field, char key[KEY_BYTES])
{
    db_key_write(name, key, KEY_BYTES);
    strcat(key, field);
    return key;
}

/* An empty text if it isn't there. */
static void get_text(Database *db, const char *name, const char *field, char *text, size_t size)
{
    char key[KEY_BYTES];

    if (db_get_text(db, key_of(name, field, key), text, size, NULL) != OK)
        text[0] = '\0';
}

static bool is_there(Database *db, const char *name)
{
    char key[KEY_BYTES];
    DbType type;

    return db_get_type(db, key_of(name, "", key), &type) == OK;
}

static Error remove_network(Database *known, const char *name)
{
    char key[KEY_BYTES];
    Error e = db_remove(known, key_of(name, "", key));

    return e == OK ? db_flush(known) : e;
}

typedef struct {
    char name[NAME_BYTES];
    bool has_signal, needs_password, known;
    int64_t signal;
} Network;

typedef struct {
    unsigned count;
    Network list[NETWORKS_MOST];
} Networks;

static const Network *find_network(const Networks *networks, const char *name)
{
    for (unsigned i = 0; i < networks->count; i++)
        if (strcmp(networks->list[i].name, name) == 0)
            return &networks->list[i];
    return NULL;
}

/* Adds the names of a database that aren't in the list yet. */
static Error add_names(Networks *networks, Database *db)
{
    Keys *keys;
    Error e = db_keys_start(db, "", &keys);

    while (e == OK && networks->count < NETWORKS_MOST) {
        Network *n = &networks->list[networks->count];
        DbValue value = { 0 };

        *n = (Network){ 0 };
        e = db_keys_next(keys, n->name, sizeof n->name, &value);
        if (e == OK && !find_network(networks, n->name))
            networks->count++;
    }
    if (keys)
        db_keys_end(keys);
    return e == ERROR_KEYS_END ? OK : e;
}

/* The width of the column of names. */
static unsigned count_characters(const char *text)
{
    size_t size = strlen(text);
    unsigned count = 0;

    for (size_t at = 0; at < size; count++)
        at = utf8_next(text, size, at);
    return count;
}

static unsigned widest_name(const Networks *networks)
{
    unsigned widest = 0;

    for (unsigned i = 0; i < networks->count; i++) {
        unsigned width = count_characters(networks->list[i].name);

        widest = width > widest ? width : widest;
    }
    return widest;
}

/* With the space of its column, in one color. */
static void print_name(KshellColor color, const char *name, unsigned width)
{
    kshell_print(color, "%s%*s", name, (int)(width - count_characters(name)) + 2, "");
}

static Networks *create_networks(void)
{
    Networks *networks = mem_alloc(sizeof *networks);

    if (networks)
        networks->count = 0;
    else
        print_error("wifi", ERROR_NO_MEMORY);
    return networks;
}

/* ---- wifi ---- */

/* Of the Wi-Fi now, or "". */
static void get_address(char address[ADDRESS_BYTES])
{
    Database *wifi;
    bool connected = false;

    address[0] = '\0';
    if (db_open("/net/interfaces/wifi", OPEN_READ, &wifi, NULL, OPEN_LIMIT_MS) != OK)
        return;
    if (db_get_bool(wifi, "connected", &connected) != OK || !connected ||
        db_get_text(wifi, "address", address, ADDRESS_BYTES, NULL) != OK)
        address[0] = '\0';
    db_abandon(wifi);
}

/* The network that is connected or being joined. */
static void print_present(Database *known, const Networks *networks)
{
    char state[16], address[ADDRESS_BYTES], key[KEY_BYTES];
    int64_t signal;

    for (unsigned i = 0; i < networks->count; i++) {
        const char *name = networks->list[i].name;

        get_text(known, name, "/state", state, sizeof state);
        bool connected = strcmp(state, "connected") == 0;
        if (!connected && strcmp(state, "joining") != 0)
            continue;
        kshell_print(COLOR_NAME, "%s", name);
        kshell_print(COLOR_NORMAL, ": ");
        kshell_print(connected ? COLOR_GOOD : COLOR_NORMAL, "%s", state);
        if (connected && db_get_int(known, key_of(name, "/signal", key), &signal) == OK)
            kshell_print(COLOR_NORMAL, ", %" PRId64 " dBm", signal);
        get_address(address);
        if (connected)
            kshell_print(COLOR_NORMAL, ", %s", *address ? address : "without an address yet");
        kshell_print(COLOR_NORMAL, "\n");
        return;
    }
    kshell_print(COLOR_NORMAL, "not connected\n");
}

static void print_known(Database *known, const Networks *networks)
{
    unsigned width = widest_name(networks);
    char state[16], error[64], key[KEY_BYTES];

    if (networks->count == 0) {
        kshell_print(COLOR_NORMAL, "\nno network is known; wifi join adds one\n");
        return;
    }
    kshell_print(COLOR_NORMAL, "\nknown networks:\n");
    for (unsigned i = 0; i < networks->count; i++) {
        const char *name = networks->list[i].name;
        bool saved = false;

        get_text(known, name, "/state", state, sizeof state);
        get_text(known, name, "/error", error, sizeof error);
        db_get_bool(known, key_of(name, "/saved", key), &saved);
        bool failed = strcmp(state, "failed") == 0;
        KshellColor color = failed ? COLOR_ERROR : COLOR_NORMAL;
        print_name(failed ? COLOR_ERROR : COLOR_NAME, name, width);
        kshell_print(strcmp(state, "connected") == 0 ? COLOR_GOOD : color, "%s", state);
        kshell_print(color, "%s%s%s\n", *error ? ": " : "", error, saved ? "" : ", not saved");
    }
}

static void show_wifi(void)
{
    Networks *networks;
    Database *known;

    if (!open_wifi(KNOWN, OPEN_READ, &known))
        return;
    networks = create_networks();
    if (networks) {
        Error e = add_names(networks, known);

        if (e != OK)
            print_error(KNOWN, e);
        if (radio_is_on(COLOR_NORMAL))
            print_present(known, networks);
        print_known(known, networks);
    }
    mem_free(networks);
    db_abandon(known);
}

/* ---- wifi scan ---- */

/* The strongest first. */
static void sort_networks(Networks *networks)
{
    for (unsigned i = 1; i < networks->count; i++) {
        Network moved = networks->list[i];
        unsigned to = i;

        for (; to > 0 && networks->list[to - 1].signal < moved.signal; to--)
            networks->list[to] = networks->list[to - 1];
        networks->list[to] = moved;
    }
}

static void read_nearby(Networks *networks, Database *nearby, Database *known)
{
    char key[KEY_BYTES];

    for (unsigned i = 0; i < networks->count; i++) {
        Network *n = &networks->list[i];

        n->has_signal = db_get_int(nearby, key_of(n->name, "/signal", key), &n->signal) == OK;
        if (!n->has_signal)
            n->signal = INT64_MIN; /* it has just gone */
        db_get_bool(nearby, key_of(n->name, "/needs_password", key), &n->needs_password);
        n->known = is_there(known, n->name);
    }
}

static void print_nearby(const Networks *networks)
{
    unsigned width = widest_name(networks);

    for (unsigned i = 0; i < networks->count; i++) {
        const Network *n = &networks->list[i];

        if (!n->has_signal)
            continue;
        print_name(COLOR_NAME, n->name, width);
        kshell_print(COLOR_NORMAL, "%4" PRId64 " dBm  %s%s\n", n->signal,
                     n->needs_password ? "password" : "open", n->known ? "  known" : "");
    }
    if (networks->count == 0)
        kshell_print(COLOR_NORMAL, "no network was found\n");
}

/* In kshell-work. The computer searches while `nearby` is open. */
static void search_and_print(void)
{
    Database *nearby, *known;
    Networks *networks;

    if (!open_wifi(NEARBY, OPEN_READ, &nearby))
        return;
    while (wait_more(SEARCH_MS))
        ;
    networks = create_networks();
    if (networks && open_wifi(KNOWN, OPEN_READ, &known)) {
        Error e = add_names(networks, nearby);

        if (e != OK)
            print_error(NEARBY, e);
        read_nearby(networks, nearby, known);
        db_abandon(known);
        sort_networks(networks);
        print_nearby(networks);
    }
    mem_free(networks);
    db_abandon(nearby);
}

static void scan(void)
{
    work(search_and_print, "wifi", "Searching", "", SEARCH_MS);
}

/* ---- wifi join ---- */

/* From the command to its end. */
typedef struct {
    char name[NAME_BYTES];
    bool worked;         /* it is known already, and stays whatever happens */
    bool has_password;
    KshellLine password;
    bool open;           /* found nearby, and needs none */
    Error error;         /* of the calls */
    char state[16];      /* the last one seen */
    char failure[64];    /* why, if it is "failed" */
    char address[ADDRESS_BYTES];
} Joining;

static Joining *joining;

static void end_joining(void)
{
    crypto_wipe(joining, sizeof *joining);
    mem_free(joining);
    joining = NULL;
}

/* Is it joined by itself? Not one whose first join failed, which is only still in the list. */
static bool has_worked(Database *known, const char *name)
{
    char state[16], key[KEY_BYTES];
    bool saved = false;

    if (!is_there(known, name))
        return false;
    get_text(known, name, "/state", state, sizeof state);
    db_get_bool(known, key_of(name, "/saved", key), &saved);
    return saved || strcmp(state, "failed") != 0;
}

/* Joins it, new or with another password. */
static Error start_joining(Database *known)
{
    char key[KEY_BYTES];
    Error e = OK;

    if (!joining->has_password || !is_there(known, joining->name))
        e = db_set_empty(known, key_of(joining->name, "", key), DB_OBJECT);
    if (e == OK && joining->has_password)
        e = db_set_text(known, key_of(joining->name, "/password", key), joining->password.text);
    return e == OK ? db_flush(known) : e;
}

static void wait_joined(Database *known)
{
    Joining *j = joining;
    char key[KEY_BYTES];

    /* No limit: the kernel has its own, and always ends. */
    do {
        j->error = db_get_text(known, key_of(j->name, "/state", key), j->state, sizeof j->state, NULL);
        if (j->error != OK || strcmp(j->state, "connected") == 0 || strcmp(j->state, "failed") == 0)
            break;
    } while (wait_more(UINT32_MAX));
    get_text(known, j->name, "/error", j->failure, sizeof j->failure);
}

/* The router gives it a moment after the network is joined. */
static void wait_address(void)
{
    uint64_t start = time_now_us();

    do
        get_address(joining->address);
    while (!*joining->address && time_now_us() - start < OPEN_LIMIT_MS * UINT64_C(1000) && wait_more(UINT32_MAX));
}

/* In kshell-work. */
static void join_network(void)
{
    Joining *j = joining;
    Database *known;

    j->error = db_open(KNOWN, OPEN_WRITE, &known, NULL, OPEN_LIMIT_MS);
    if (j->error != OK)
        return;
    j->error = start_joining(known);
    if (j->error == OK) {
        wait_joined(known);
        if (j->error == OK && strcmp(j->state, "connected") == 0)
            wait_address();
        else if (j->error == OK && !j->worked)
            remove_network(known, j->name); /* it failed, or was cancelled */
    }
    db_abandon(known);
}

static void print_joined(void)
{
    const Joining *j = joining;

    if (j->error == ERROR_IN_USE)
        kshell_print(COLOR_ERROR, "another network is being joined\n");
    else if (j->error != OK)
        print_error(j->name, j->error);
    else if (strcmp(j->state, "connected") == 0)
        kshell_print(COLOR_GOOD, "Connected: %s\n", *j->address ? j->address : "without an address yet");
    else if (strcmp(j->state, "failed") == 0)
        kshell_print(COLOR_ERROR, "%s: %s%s\n", j->name, j->failure,
                     j->worked ? "; it keeps the old password" : "");
    else if (j->worked) { /* the kernel has no way to give up only the new password */
        kshell_print(COLOR_NAME, "%s", j->name);
        kshell_print(COLOR_NORMAL, " is still known, and the new password is still being tried\n");
    } else {
        kshell_print(COLOR_NORMAL, "cancelled, ");
        kshell_print(COLOR_NAME, "%s", j->name);
        kshell_print(COLOR_NORMAL, " wasn't joined\n");
    }
}

static void join(void)
{
    work(join_network, "wifi", "Joining ", joining->name, JOINING_MS);
    crypto_wipe(&joining->password, sizeof joining->password);
    print_joined();
    end_joining();
}

static void ask_password(void)
{
    bool typed = kshell_ask_line("Password: ", &joining->password, true);
    size_t size = joining->password.size;

    if (typed && size > PASSWORD_MOST) {
        kshell_print(COLOR_ERROR, "a password has at most %d bytes\n", PASSWORD_MOST);
    } else if (!typed || (size == 0 && joining->worked)) {
        kshell_print(COLOR_NORMAL, "nothing was changed\n");
    } else {
        joining->has_password = size > 0; /* without one it may be an open network that doesn't tell its name */
        join();
        return;
    }
    end_joining();
}

/* In kshell-work. One that isn't found may be hidden. */
static void look_nearby(void)
{
    Database *nearby;
    char key[KEY_BYTES];
    bool needs_password = true;

    joining->error = db_open(NEARBY, OPEN_READ, &nearby, NULL, OPEN_LIMIT_MS);
    if (joining->error != OK)
        return;
    key_of(joining->name, "/needs_password", key);
    while (db_get_bool(nearby, key, &needs_password) != OK && wait_more(SEARCH_MS))
        ;
    joining->open = !needs_password;
    db_abandon(nearby);
}

static void find_and_join(void)
{
    work(look_nearby, "wifi", "Looking for ", joining->name, SEARCH_MS);
    if (joining->error == OK && !atomic_load(&cancelled)) {
        if (joining->open)
            join();
        else
            ask_password();
        return;
    }
    if (joining->error != OK)
        print_error(joining->name, joining->error);
    else
        kshell_print(COLOR_NORMAL, "nothing was changed\n");
    end_joining();
}

static void start_join(const char *name)
{
    Database *known;

    if (!name_is_right(name) || !radio_is_on(COLOR_ERROR) || !open_wifi(KNOWN, OPEN_READ, &known))
        return;
    bool worked = has_worked(known, name);
    db_abandon(known);
    joining = mem_alloc(sizeof *joining);
    if (!joining) {
        print_error("wifi", ERROR_NO_MEMORY);
        return;
    }
    *joining = (Joining){ .worked = worked };
    strcpy(joining->name, name);
    if (worked) {
        kshell_print(COLOR_NAME, "%s", name);
        kshell_print(COLOR_NORMAL, " is known, and is joined by itself. Type a new password, or Esc.\n");
    }
    kshell_then(worked ? ask_password : find_and_join);
}

/* ---- wifi forget ---- */

static void forget(const char *name)
{
    Database *known;

    if (!name_is_right(name) || !open_wifi(KNOWN, OPEN_WRITE, &known))
        return;
    Error e = remove_network(known, name);
    db_abandon(known);
    if (e == ERROR_NOT_FOUND)
        kshell_print(COLOR_ERROR, "%s isn't known; wifi lists those that are\n", name);
    else if (e != OK)
        print_error(name, e);
    else {
        kshell_print(COLOR_NAME, "%s", name);
        kshell_print(COLOR_NORMAL, " is forgotten\n");
    }
}

/* ---- The command wifi ---- */

static void run_wifi(unsigned count, char **words)
{
    const char *what = count > 0 ? words[0] : "";

    if (count == 0) {
        show_wifi();
    } else if (strcmp(what, "join") == 0 && kshell_from_script()) { /* also with a password after the name */
        kshell_print(COLOR_ERROR, "wifi join needs somebody at the keys\n");
    } else if (count == 1 && strcmp(what, "scan") == 0) {
        if (radio_is_on(COLOR_ERROR))
            kshell_then(scan);
    } else if (count == 2 && strcmp(what, "join") == 0) {
        start_join(words[1]);
    } else if (count == 2 && strcmp(what, "forget") == 0) {
        forget(words[1]);
    } else {
        kshell_print(COLOR_ERROR, "usage: wifi, wifi scan, wifi join NAME or wifi forget NAME\n");
    }
}

static Networks *offered; /* from candidate 0 until the last one */

static void add_offered(const char *path)
{
    Database *db;

    if (offered && db_open(path, OPEN_READ, &db, NULL, OPEN_LIMIT_MS) == OK) {
        add_names(offered, db);
        db_abandon(db);
    }
}

/* Those nearby are the ones that the last search found: Tab doesn't wait for another. */
static const char *complete_name(bool nearby, unsigned n)
{
    if (n == 0) {
        mem_free(offered);
        offered = mem_alloc(sizeof *offered);
        if (offered)
            offered->count = 0;
        if (nearby)
            add_offered(NEARBY);
        add_offered(KNOWN);
    }
    if (offered && n < offered->count)
        return offered->list[n].name;
    mem_free(offered);
    offered = NULL;
    return NULL;
}

static const char *complete_wifi(unsigned count, char **words, unsigned n)
{
    static const char *const whats[] = { "scan", "join", "forget" };

    if (count == 1)
        return n < sizeof whats / sizeof whats[0] ? whats[n] : NULL;
    bool joins = strcmp(words[0], "join") == 0;
    return count == 2 && (joins || strcmp(words[0], "forget") == 0) ? complete_name(joins, n) : NULL;
}

/* ---- ping ---- */

#define PING_MS 1000 /* the wait for an answer, and between two pings */
#define PING_BYTES 56
#define SCRIPT_PINGS 4

/* From the command to its end. */
typedef struct {
    char name[LINE_BYTES + 1];
    char address[ADDRESS_BYTES];
    char path[LINE_BYTES + sizeof "/net/names/"];
    uint64_t next_us; /* when the next one goes */
    unsigned sent, answered;
    unsigned least, most; /* in tenths of a millisecond, as those of /net/ping */
    uint64_t total;
    bool over;   /* cancelled, or nothing can be sent */
    Error error; /* of the last one */
    unsigned time;
} Pinging;

static Pinging *pinging;

static void print_tenths(const char *before, uint64_t tenths)
{
    kshell_print(COLOR_NORMAL, "%s%" PRIu64 ".%u ms", before, tenths / 10, (unsigned)(tenths % 10));
}

static void end_pinging(void)
{
    const Pinging *p = pinging;

    if (p->sent > 0) {
        kshell_print(COLOR_NORMAL, "%u sent, %u answered", p->sent, p->answered);
        if (p->answered > 0) {
            print_tenths(": least ", p->least);
            print_tenths(", average ", (p->total + p->answered / 2) / p->answered);
            print_tenths(", most ", p->most);
        }
        kshell_print(COLOR_NORMAL, "\n");
    }
    mem_free(pinging);
    pinging = NULL;
}

/* "12.4" */
static unsigned read_tenths(const char *text)
{
    unsigned whole = 0, tenths = 0;

    sscanf(text, "%u.%u", &whole, &tenths);
    return whole * 10 + tenths;
}

/* In kshell-work. Each ping has a stream of its own, so that a late answer isn't taken for that of the next. */
static void send_ping(void)
{
    static const char data[PING_BYTES];
    Pinging *p = pinging;
    char time[16] = "";
    Stream *ping;

    while (!atomic_load(&cancelled) && time_now_us() < p->next_us)
        thread_sleep(10);
    p->over = atomic_load(&cancelled);
    if (p->over)
        return;
    p->next_us = time_now_us() + PING_MS * 1000;
    p->error = stream_open(p->path, OPEN_WRITE, &ping, PING_MS);
    if (p->error == OK) {
        p->error = stream_write(ping, data, sizeof data, NULL, 0);
        p->over = p->error != OK;
        if (!p->over) {
            p->sent++;
            p->error = stream_read(ping, time, sizeof time - 1, NULL, PING_MS);
        }
        stream_close(ping);
    } else {
        p->over = true;
    }
    p->time = read_tenths(time);
}

static void count_answer(void)
{
    Pinging *p = pinging;

    p->least = p->answered == 0 || p->time < p->least ? p->time : p->least;
    p->most = p->time > p->most ? p->time : p->most;
    p->total += p->time;
    p->answered++;
}

/* Nothing: the first line of the command says how to end it, and another would come and go each second. */
static void show_nothing(char *text, size_t size)
{
    (void)size;
    text[0] = '\0';
}

/* One ping, whose line then shows, and then the next. */
static void ping_next(void)
{
    static const KshellProgress progress = { show_nothing, cancel, .esc_cancels = true };
    Pinging *p = pinging;

    kshell_work(send_ping, "ping", &progress);
    if (p->over) {
        if (p->error != OK)
            print_error(p->name, p->error);
        end_pinging();
        return;
    }
    if (p->error == OK) {
        count_answer();
        print_tenths("", p->time);
        kshell_print(COLOR_NORMAL, "\n");
    } else {
        bool silent = p->error == ERROR_TIME_LIMIT;
        kshell_print(silent ? COLOR_WARNING : COLOR_NORMAL, "%s\n",
                     silent ? "no answer" : error_text(p->error));
    }
    p->error = OK;
    if (kshell_from_script() && p->sent == SCRIPT_PINGS)
        end_pinging();
    else
        kshell_then(ping_next);
}

/* An address needs no search. A name has a letter, but no ":". */
static bool is_address(const char *name)
{
    return strchr(name, ':') || name[strspn(name, "0123456789.")] == '\0';
}

/* In kshell-work. */
static void find_address(void)
{
    Pinging *p = pinging;
    Database *names;

    snprintf(p->path, sizeof p->path, "/net/names/%s", p->name);
    p->error = db_open(p->path, OPEN_READ, &names, NULL, OPEN_LIMIT_MS);
    if (p->error != OK)
        return;
    p->error = db_get_text(names, "addresses/0", p->address, sizeof p->address, NULL);
    db_abandon(names);
}

static void start_pinging(void)
{
    Pinging *p = pinging;

    if (is_address(p->name))
        snprintf(p->address, sizeof p->address, "%.*s", ADDRESS_BYTES - 1, p->name); /* none is longer */
    else
        work(find_address, "ping", "Looking for ", p->name, OPEN_LIMIT_MS);
    if (p->error != OK || atomic_load(&cancelled)) {
        if (p->error != OK)
            print_error(p->name, p->error);
        end_pinging();
        return;
    }
    snprintf(p->path, sizeof p->path, "/net/ping/%s", p->address);
    kshell_print(COLOR_NAME, "%s", p->name);
    kshell_print(COLOR_NORMAL, "%s%s%s\n", is_address(p->name) ? "" : ": ",
                 is_address(p->name) ? "" : p->address, kshell_from_script() ? "" : ". Esc ends");
    kshell_then(ping_next);
}

static void run_ping(unsigned count, char **words)
{
    (void)count;
    if (words[0][0] == '\0' || strchr(words[0], '/')) {
        kshell_print(COLOR_ERROR, "%s: not a name or address\n", words[0]);
        return;
    }
    pinging = mem_alloc(sizeof *pinging);
    if (!pinging) {
        print_error("ping", ERROR_NO_MEMORY);
        return;
    }
    *pinging = (Pinging){ 0 };
    strcpy(pinging->name, words[0]);
    atomic_store(&cancelled, false);
    kshell_then(start_pinging);
}

const KshellCommand network_commands[] = {
    { "wifi", "[WHAT] [NAME...]", "shows the Wi-Fi; also wifi scan, wifi join NAME, wifi forget NAME", false,
      run_wifi, complete_wifi },
    { "ping", "NAME", "asks another computer for an answer, once a second", false, run_ping, NULL },
    { 0 },
};
