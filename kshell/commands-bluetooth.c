/* The command "pair", and what kshell shows when it opens without a keyboard. All through /dev/bluetooth, as a program
 * would; the module gives only the texts. A call on it may get stuck, so each is made in the other thread. */
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "bluetooth.h"
#include "database.h"
#include "driver.h"
#include "internal.h"
#include "part.h"
#include "platform.h"

#define FOLDER "/dev/bluetooth/"
#define LOOK_US 200000 /* between two looks at a database */

/* One of `nearby` or `paired`. */
typedef struct {
    char address[18]; /* its key; empty: this place is free */
    char name[48];    /* or empty */
    char kind[10];
    char state[12]; /* of `paired` */
    int64_t signal; /* of `nearby`, as the next ones; 0: not known */
    bool close;
    bool here, was_here;
} Peer;

static Error open_file(const char *path, unsigned how, Database **db)
{
    return db_open(path, how, db, NULL, OPEN_LIMIT_MS);
}

static void print_error(Error e)
{
    bool none = e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE;

    kshell_print(COLOR_ERROR, "%s\n", none ? "there is no Bluetooth" : error_text(e));
}

/* An empty text if it isn't there. */
static Error get_text(Database *db, const char *address, const char *field, char *text, size_t size)
{
    char key[40];

    text[0] = '\0';
    snprintf(key, sizeof key, "%s/%s", address, field);
    return db_get_text(db, key, text, size, NULL);
}

/* Gives the module the change, or forgets it. */
static Error finish(Database *db, Error e)
{
    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static const char *name_of(const Peer *peer)
{
    return peer->name[0] ? peer->name : peer->address;
}

static int count_characters(const char *text)
{
    size_t size = strlen(text);
    int count = 0;

    for (size_t at = 0; at < size; at = utf8_next(text, size, at))
        count++;
    return count;
}

static void print_name(const char *text, int width)
{
    int characters = count_characters(text);

    kshell_print(COLOR_NAME, "%s%*s", text, width > characters ? width - characters : 0, "");
}

/* ---- What is paired ---- */

#define PAIRED_MOST 24 /* the module keeps 8, and 8 that failed */

typedef struct {
    Database *db;
    unsigned count;
    Peer peers[PAIRED_MOST];
} PairedList;

static void free_paired(PairedList *list)
{
    if (list)
        db_close(list->db);
    mem_free(list);
}

/* To be given to free_paired. After an error *out is NULL. */
static Error read_paired(PairedList **out)
{
    PairedList *list = mem_alloc(sizeof *list);
    Keys *keys;
    DbValue value = { 0 };

    *out = NULL;
    if (!list)
        return ERROR_NO_MEMORY;
    memset(list, 0, sizeof *list);
    Error e = open_file(FOLDER "paired", OPEN_WRITE, &list->db);
    if (e != OK) {
        mem_free(list);
        return e;
    }
    e = db_keys_start(list->db, "", &keys);
    if (e == OK) {
        while (list->count < PAIRED_MOST &&
               (e = db_keys_next(keys, list->peers[list->count].address, sizeof list->peers[0].address, &value)) == OK) {
            Peer *peer = &list->peers[list->count];

            get_text(list->db, peer->address, "name", peer->name, sizeof peer->name);
            get_text(list->db, peer->address, "kind", peer->kind, sizeof peer->kind);
            if (get_text(list->db, peer->address, "state", peer->state, sizeof peer->state) == OK)
                list->count++; /* or else it went away meanwhile */
        }
        db_keys_end(keys);
    }
    if (e != OK && e != ERROR_KEYS_END) {
        free_paired(list);
        return e;
    }
    *out = list;
    return OK;
}

static void print_paired(void)
{
    PairedList *list;
    Error e = read_paired(&list);
    int width = 0;

    if (e != OK) {
        print_error(e);
        return;
    }
    if (list->count == 0)
        kshell_print(COLOR_NORMAL, "Nothing is paired.\n");
    for (unsigned i = 0; i < list->count; i++) {
        int characters = count_characters(list->peers[i].name);
        width = characters > width ? characters : width;
    }
    for (unsigned i = 0; i < list->count; i++) {
        const Peer *peer = &list->peers[i];

        print_name(peer->name, width);
        kshell_print(COLOR_NORMAL, "  %s  %-8s  ", peer->address, peer->kind);
        kshell_print(strcmp(peer->state, "connected") == 0 ? COLOR_GOOD : COLOR_NORMAL, "%s\n",
                     peer->state);
    }
    free_paired(list);
}

/* An address, or the name of only one. NULL after printing why. */
static const Peer *find_paired(const PairedList *list, const char *word)
{
    const Peer *found = NULL;
    unsigned count = 0;

    for (unsigned i = 0; i < list->count; i++) {
        const Peer *peer = &list->peers[i];

        if (strcasecmp(peer->address, word) == 0)
            return peer;
        if (*word && strcmp(peer->name, word) == 0) {
            found = peer;
            count++;
        }
    }
    if (count == 0)
        kshell_print(COLOR_ERROR, "%s: nothing paired has this name or address; pair list shows them\n", word);
    else if (count > 1)
        kshell_print(COLOR_ERROR, "%u are named %s: give the address; pair list shows it\n", count, word);
    return count == 1 ? found : NULL;
}

static void forget(const char *word)
{
    PairedList *list;
    Error e = read_paired(&list);

    if (e != OK) {
        print_error(e);
        return;
    }
    const Peer *peer = find_paired(list, word);
    if (peer) {
        e = finish(list->db, db_remove(list->db, peer->address));
        if (e == OK || e == ERROR_NOT_FOUND) { /* it went away by itself */
            kshell_print(COLOR_NAME, "%s", name_of(peer));
            kshell_print(COLOR_NORMAL, " is forgotten.\n");
        } else {
            print_error(e);
        }
    }
    free_paired(list);
}

/* ---- Pairing a new one ---- */

#define PLACES 99      /* a number of two digits for each one that was found */
#define MOST_SHOWN 20
#define LIST_US 1000000 /* between two lists. The names come a little after the addresses */

typedef struct {
    Database *nearby, *paired;
    Error error; /* of the last work */

    Peer places[PLACES]; /* number 1 is the first */
    bool changed;        /* since the list was shown */
    bool listed;         /* it was, at least once */
    uint64_t listed_us, looked_us;
    char typed[3];
    char line[24]; /* what the present line shows */

    Peer *chosen;
    bool was_paired; /* it had an entry before: then a failure leaves it */
    char state[12], number[11], reason[64];
} Pairing;

static Pairing *pairing; /* while the command runs */

/* Shows what was printed since output_clear, in the middle of the command. It stays the output, for a new screen. */
static void show_printed(void)
{
    output_finish();
    OutputText output = output_text();
    text_show(output.text, 0, output.size);
}

static void show_line(const char *text)
{
    snprintf(pairing->line, sizeof pairing->line, "%s", text);
    kshell_show_line(pairing->line);
}

static bool is_leaving(KshellKey key)
{
    return key == KEY_ESCAPE || key == KEY_CTRL('C');
}

/* ---- Its work in the other thread ---- */

static void close_pairing(void)
{
    if (pairing->nearby)
        db_close(pairing->nearby);
    if (pairing->paired)
        db_close(pairing->paired);
    mem_free(pairing);
    pairing = NULL;
}

/* The one with this address, or a place for it. When all are taken, that of one that is gone. NULL: there is none. */
static Peer *place_of(const char *address)
{
    Peer *unused = NULL, *gone = NULL;

    for (int i = 0; i < PLACES; i++) {
        Peer *peer = &pairing->places[i];

        if (strcmp(peer->address, address) == 0)
            return peer;
        if (!unused && !peer->address[0])
            unused = peer;
        if (!gone && !peer->here && !peer->was_here)
            gone = peer;
    }
    Peer *place = unused ? unused : gone;
    if (place) {
        *place = (Peer){ 0 };
        snprintf(place->address, sizeof place->address, "%s", address);
    }
    return place;
}

/* The signal changes all the time, so by itself it doesn't bring a new list. */
static void update_place(const Peer *now)
{
    Peer *place = place_of(now->address);

    if (!place)
        return;
    if (strcmp(place->name, now->name) != 0 || strcmp(place->kind, now->kind) != 0 || place->close != now->close)
        pairing->changed = true;
    bool was_here = place->was_here;
    *place = *now;
    place->here = true;
    place->was_here = was_here;
}

/* Only the keyboards and mice, or only the others. *found: there was one. */
static Error look_for(bool others, bool *found)
{
    Keys *keys;
    DbValue value = { 0 };
    Peer now = { 0 };
    char key[40];
    Error e = db_keys_start(pairing->nearby, "", &keys);

    *found = false;
    if (e != OK)
        return e;
    while ((e = db_keys_next(keys, now.address, sizeof now.address, &value)) == OK) {
        if (get_text(pairing->nearby, now.address, "kind", now.kind, sizeof now.kind) != OK ||
            (strcmp(now.kind, "other") == 0) != others)
            continue;
        get_text(pairing->nearby, now.address, "name", now.name, sizeof now.name);
        now.signal = 0;
        snprintf(key, sizeof key, "%s/signal", now.address);
        db_get_int(pairing->nearby, key, &now.signal);
        now.close = false;
        snprintf(key, sizeof key, "%s/close", now.address);
        db_get_bool(pairing->nearby, key, &now.close);
        update_place(&now);
        *found = true;
    }
    db_keys_end(keys);
    return e == ERROR_KEYS_END ? OK : e;
}

static void look_nearby(void)
{
    bool found;

    for (int i = 0; i < PLACES; i++) {
        pairing->places[i].was_here = pairing->places[i].here;
        pairing->places[i].here = false;
    }
    pairing->error = look_for(false, &found);
    if (pairing->error == OK && !found)
        pairing->error = look_for(true, &found);
    for (int i = 0; i < PLACES; i++)
        if (pairing->places[i].here != pairing->places[i].was_here)
            pairing->changed = true;
}

static void begin_pairing(void)
{
    const char *address = pairing->chosen->address;

    pairing->number[0] = '\0';
    pairing->was_paired = get_text(pairing->paired, address, "state", pairing->state, sizeof pairing->state) == OK;
    pairing->error = finish(pairing->paired, db_set_empty(pairing->paired, address, DB_OBJECT));
}

static void look_at_pairing(void)
{
    Peer *peer = pairing->chosen;
    char name[sizeof peer->name];

    get_text(pairing->paired, peer->address, "number", pairing->number, sizeof pairing->number);
    get_text(pairing->paired, peer->address, "error", pairing->reason, sizeof pairing->reason);
    if (get_text(pairing->paired, peer->address, "name", name, sizeof name) == OK && name[0])
        memcpy(peer->name, name, sizeof name);
    pairing->error = get_text(pairing->paired, peer->address, "state", pairing->state, sizeof pairing->state);
}

static void remove_chosen(void)
{
    pairing->error = finish(pairing->paired, db_remove(pairing->paired, pairing->chosen->address));
}

static void work(void (*function)(void))
{
    kshell_work(function, "Bluetooth", NULL);
}

/* ---- The list ---- */

static void print_peer(int number, const Peer *peer, int width)
{
    kshell_print(COLOR_NORMAL, "%-2d ", number);
    print_name(name_of(peer), width);
    kshell_print(COLOR_NORMAL, "  %-8s", peer->kind);
    if (peer->signal != 0)
        kshell_print(COLOR_NORMAL, "  %3d dBm", (int)peer->signal);
    kshell_print(COLOR_NORMAL, "%s\n", peer->close ? "  close" : "");
}

static void print_list(void)
{
    int width = 0, shown = 0;

    for (int i = 0; i < PLACES; i++)
        if (pairing->places[i].here) {
            int characters = count_characters(name_of(&pairing->places[i]));
            width = characters > width ? characters : width;
        }
    for (int i = 0; i < PLACES && shown < MOST_SHOWN; i++)
        if (pairing->places[i].here) {
            print_peer(i + 1, &pairing->places[i], width);
            shown++;
        }
    if (shown == 0)
        kshell_print(COLOR_NORMAL, "Nothing is found now.\n");
}

static bool is_anyone_here(void)
{
    for (int i = 0; i < PLACES; i++)
        if (pairing->places[i].here)
            return true;
    return false;
}

static void ask_which(void)
{
    char line[sizeof pairing->line];

    snprintf(line, sizeof line, "Which one? %s", pairing->typed);
    show_line(line);
}

/* Below the line of before, which stays. */
static void show_list(void)
{
    if (pairing->line[0])
        view_print(COLOR_NORMAL, "\n");
    output_clear();
    print_list();
    show_printed();
    pairing->changed = false;
    pairing->listed = true;
    pairing->listed_us = time_now_us();
    ask_which();
}

static void show_list_if_changed(void)
{
    if (pairing->changed && time_now_us() - pairing->listed_us >= LIST_US && (pairing->listed || is_anyone_here()))
        show_list();
}

/* ---- The keys ---- */

/* After Enter. NULL after saying that it isn't there. */
static Peer *take_number(void)
{
    int number = 0;

    for (const char *digit = pairing->typed; *digit; digit++)
        number = number * 10 + (*digit - '0');
    pairing->typed[0] = '\0';
    view_print(COLOR_NORMAL, "\n");
    Peer *peer = number >= 1 && number <= PLACES ? &pairing->places[number - 1] : NULL;
    if (peer && peer->here)
        return peer;
    output_clear();
    if (peer && peer->address[0])
        kshell_print(COLOR_ERROR, "%s isn't in the list any more\n", name_of(peer));
    else
        kshell_print(COLOR_ERROR, "%d isn't in the list\n", number);
    show_printed();
    ask_which();
    return NULL;
}

/* True if the number has changed. */
static bool edit_number(KshellKey key)
{
    size_t size = strlen(pairing->typed);

    if (key >= '0' && key <= '9' && size < sizeof pairing->typed - 1) {
        pairing->typed[size] = (char)key;
        pairing->typed[size + 1] = '\0';
        return true;
    }
    if (key == KEY_BACKSPACE && size > 0) {
        pairing->typed[size - 1] = '\0';
        return true;
    }
    return false;
}

/* False to leave. */
static bool choose(void)
{
    KshellKey key;

    pairing->chosen = NULL;
    while (!pairing->chosen) {
        if (time_now_us() - pairing->looked_us >= LOOK_US) {
            work(look_nearby);
            pairing->looked_us = time_now_us();
            if (pairing->error != OK)
                return false;
            show_list_if_changed();
        }
        if (!kshell_look_key(&key, pairing->line)) {
            kshell_wait(10);
            continue;
        }
        if (is_leaving(key))
            return false;
        if (!pairing->listed) /* there is nothing to choose yet */
            continue;
        if (key == KEY_ENTER && pairing->typed[0])
            pairing->chosen = take_number();
        else if (edit_number(key))
            ask_which();
    }
    return true;
}

/* ---- The pairing ---- */

static void say_not_begun(void)
{
    const char *name = name_of(pairing->chosen);

    switch (pairing->error) {
    case ERROR_NOT_FOUND: kshell_print(COLOR_ERROR, "%s isn't there any more\n", name); break;
    case ERROR_IN_USE: kshell_print(COLOR_ERROR, "another pairing is running\n"); break;
    case ERROR_NO_MEMORY: kshell_print(COLOR_ERROR, "no room for another: pair forget NAME makes some\n"); break;
    case ERROR_BAD_REQUEST:
        kshell_print(COLOR_ERROR, "%s can't be paired now: it is connected, or Bluetooth is off\n", name);
        break;
    default: print_error(pairing->error);
    }
}

static void show_number(void)
{
    kshell_show_line("");
    output_clear();
    kshell_print(COLOR_TITLE, "Type %s on the new device, then Enter.\n", pairing->number);
    show_printed();
    show_line("Esc gives up.");
}

/* The next key, or 0 when it is time to look again. */
static KshellKey wait_look(void)
{
    uint64_t start = time_now_us();
    KshellKey key;

    while (time_now_us() - start < LOOK_US) {
        if (kshell_look_key(&key, pairing->line))
            return key;
        kshell_wait(10);
    }
    return 0;
}

/* Until it isn't pairing any more. False if a key gave it up. */
static bool follow_pairing(void)
{
    char shown[sizeof pairing->number] = "";

    show_line("Pairing. Esc gives up.");
    for (;;) {
        work(look_at_pairing);
        if (pairing->error != OK || strcmp(pairing->state, "pairing") != 0)
            return true;
        if (pairing->number[0] && strcmp(pairing->number, shown) != 0) {
            strcpy(shown, pairing->number);
            show_number();
        }
        if (is_leaving(wait_look()))
            return false;
    }
}

/* The search goes on after it. */
static void end_failed(void)
{
    if (pairing->error == ERROR_NOT_FOUND)
        kshell_print(COLOR_ERROR, "%s: somebody gave it up\n", name_of(pairing->chosen));
    else
        kshell_print(COLOR_ERROR, "%s: %s\n", name_of(pairing->chosen), pairing->reason);
    if (pairing->error == OK && !pairing->was_paired)
        work(remove_chosen); /* if it isn't there any more, that is what was wanted */
}

/* Erases the present line, for what is printed next. */
static void begin_text(void)
{
    show_line("");
    output_clear();
}

/* True if the command is over; what it printed isn't shown yet. */
static bool pair_chosen(void)
{
    begin_text();
    work(begin_pairing);
    if (pairing->error == ERROR_GONE)
        return true;
    if (pairing->error != OK) {
        say_not_begun();
    } else if (!follow_pairing()) {
        work(remove_chosen);
        begin_text();
        if (pairing->was_paired && pairing->error == OK) {
            kshell_print(COLOR_NAME, "%s", name_of(pairing->chosen));
            kshell_print(COLOR_NORMAL, " was paired before, and is forgotten.\n");
        }
        pairing->error = OK;
        return true;
    } else {
        begin_text();
        if (pairing->error == ERROR_GONE)
            return true;
        if (pairing->error == OK && strcmp(pairing->state, "failed") != 0) {
            bool away = strcmp(pairing->state, "away") == 0; /* it left at once */

            kshell_print(COLOR_NAME, "%s", name_of(pairing->chosen));
            kshell_print(COLOR_GOOD, " is %s.\n", away ? "paired" : "connected");
            return true;
        }
        end_failed();
    }
    show_printed();
    pairing->error = OK; /* it was told */
    pairing->changed = true; /* so that the list comes again */
    pairing->listed_us = time_now_us();
    return false;
}

static void pair_new(void)
{
    kshell_drop_keys(); /* typed before the list: no choice */
    output_clear();
    kshell_print(COLOR_TITLE, "Searching. Put the new device in pairing mode. Esc leaves.\n");
    show_printed();
    pairing->listed_us = pairing->looked_us = time_now_us();
    bool over = false;
    while (!over) {
        if (choose()) {
            over = pair_chosen();
        } else {
            begin_text();
            over = true;
        }
    }
    if (pairing->error != OK)
        print_error(pairing->error);
    work(close_pairing);
}

/* In the other thread, as every command. */
static Error open_pairing(void)
{
    Database *settings;
    bool on = true;
    Error e = open_file(FOLDER "settings", OPEN_READ, &settings);

    if (e != OK)
        return e;
    db_get_bool(settings, "on", &on);
    db_close(settings);
    if (!on)
        return ERROR_BAD_REQUEST;
    pairing = mem_alloc(sizeof *pairing);
    if (!pairing)
        return ERROR_NO_MEMORY;
    memset(pairing, 0, sizeof *pairing);
    e = open_file(FOLDER "paired", OPEN_WRITE, &pairing->paired);
    if (e == OK)
        e = open_file(FOLDER "nearby", OPEN_READ, &pairing->nearby);
    if (e != OK)
        close_pairing();
    return e;
}

/* ---- The command ---- */

static void run_new(void)
{
    if (kshell_from_script()) {
        kshell_print(COLOR_ERROR, "pair needs somebody at the keys\n");
        return;
    }
    Error e = open_pairing();
    if (e == OK)
        kshell_then(pair_new);
    else if (e == ERROR_BAD_REQUEST)
        kshell_print(COLOR_ERROR, "Bluetooth is off: set bluetooth.on yes\n");
    else
        print_error(e);
}

static void run_pair(unsigned count, char **words)
{
    if (count == 0)
        run_new();
    else if (count == 1 && strcmp(words[0], "list") == 0)
        print_paired();
    else if (count == 2 && strcmp(words[0], "forget") == 0)
        forget(words[1]);
    else
        kshell_print(COLOR_ERROR, "usage: pair, pair list, or pair forget NAME\n");
}

/* The names and then the addresses. All is read again for each candidate: there are at most 16. */
static const char *complete_paired(unsigned n)
{
    static char candidate[sizeof((Peer *)0)->name];
    PairedList *list;

    if (part_after_crash() || read_paired(&list) != OK)
        return NULL;
    bool found = n < 2 * list->count;
    if (found) {
        const Peer *peer = &list->peers[n % list->count];
        snprintf(candidate, sizeof candidate, "%s", n < list->count ? name_of(peer) : peer->address);
    }
    free_paired(list);
    return found ? candidate : NULL;
}

static const char *complete_pair(unsigned count, char **words, unsigned n)
{
    static const char *const first[] = { "list", "forget" };

    if (count == 1)
        return n < sizeof first / sizeof first[0] ? first[n] : NULL;
    return count == 2 && strcmp(words[0], "forget") == 0 ? complete_paired(n) : NULL;
}

const KshellCommand bluetooth_commands[] = {
    { "pair", "[list|forget] [NAME]", "pairs a Bluetooth device, lists or forgets them", false, run_pair,
      complete_pair },
    { 0 },
};

/* ---- Opening without a keyboard ---- */

/* The first command of a script comes sooner after the opening. It must not begin a search, which may pair. */
#define SCRIPT_US 1000000

typedef struct {
    bool may_begin; /* the search again, if it had ended */
    bool going_on;  /* it was, in some look */
    bool over;
    char message[160]; /* or empty */
} FirstKeyboard;

static FirstKeyboard *first; /* on the stack of kshell_wait_keyboard */

/* From the search on: false if the module doesn't. */
static bool begin_search(Database *db)
{
    return first->may_begin && finish(db, db_set_text(db, "state", "search")) == OK;
}

static void read_message(Database *db)
{
    char state[12], after[12], name[48] = "", number[11] = "";
    bool paired = false;

    if (db_get_text(db, "state", state, sizeof state, NULL) != OK) {
        first->over = true;
        return;
    }
    if (strcmp(state, "done") == 0) {
        if (first->going_on || (first->may_begin && !begin_search(db)))
            first->over = true;
        return; /* what it says now comes in the next look */
    }
    first->going_on = true;
    db_get_text(db, "name", name, sizeof name, NULL);
    db_get_text(db, "number", number, sizeof number, NULL);
    db_get_bool(db, "paired", &paired);
    /* Values of two states would make a wrong message. */
    if (db_get_text(db, "state", after, sizeof after, NULL) == OK && strcmp(state, after) == 0)
        bluetooth_first_message(state, name, number, paired, first->message, sizeof first->message);
}

static void look_first(void)
{
    Database *db;

    if (device_exists("keyboard")) {
        bluetooth_first_message("done", NULL, NULL, false, first->message, sizeof first->message);
        first->over = true;
    } else if (open_file(FOLDER "first_keyboard", OPEN_WRITE, &db) != OK) {
        first->over = true;
    } else {
        read_message(db);
        db_close(db);
    }
}

static void print_message(const char *message)
{
    view_print(COLOR_TITLE, message);
    view_print(COLOR_NORMAL, "\n");
}

/* False when it is time to look again. */
static bool wait_first_key(const char *message, KshellKey *key)
{
    uint64_t start = time_now_us();

    while (time_now_us() - start < LOOK_US) {
        if (!view_look_key(key)) {
            kshell_wait(10);
        } else if (*key == KEY_NEW_SCREEN) {
            kshell_show_again();
            if (*message)
                print_message(message);
        } else {
            return true;
        }
    }
    return false;
}

KshellKey kshell_wait_keyboard(void)
{
    FirstKeyboard looked = { 0 };
    char shown[sizeof looked.message] = "";
    uint64_t start = time_now_us();
    KshellKey key;

    if (device_exists("keyboard"))
        return 0;
    first = &looked;
    for (;;) {
        looked.may_begin = time_now_us() - start >= SCRIPT_US;
        work(look_first);
        if (strcmp(looked.message, shown) != 0) {
            strcpy(shown, looked.message);
            print_message(shown);
        }
        if (looked.over)
            return 0;
        if (wait_first_key(shown, &key))
            return key;
    }
}
