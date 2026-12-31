/* The known Wi-Fi networks in /settings/secrets, and their fixed addresses. The card is in memory and the NVRAM is a
 * variable, so the board's own aren't touched. With the argument "no-card" the card comes later. */
#include "settings-tests.h"

#include "network-driver.h"
#include "process-tests.h"
#include "wifi-tests.h"

#include "build/tests.h"
#include "devices/nvram.h"
#include "module.h"

#define SECRETS "/settings/secrets"

/* In all the passwords, to look for them where they can't be. */
#define SECRET "s3cr3t"

#define ODD_NAME "a/b~\"\xf0\x9f\x98\x80"      /* with a quote and an emoji */
#define ODD_KEY "a~1b~0\"\xf0\x9f\x98\x80"

/* ---- The NVRAM: one value ---- */

static struct {
    uint8_t bytes[64];
    size_t size; /* 0: there is none */
} nvram;

static Error get(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    (void)d;
    if (strcmp(name, "secrets-key") != 0 || nvram.size == 0)
        return ERROR_NVRAM_NO_VALUE;
    *got = nvram.size;
    if (nvram.size > size)
        return ERROR_BAD_REQUEST;
    memcpy(to, nvram.bytes, nvram.size);
    return OK;
}

static Error set(Device *d, const char *name, const void *from, size_t size)
{
    (void)d;
    CHECK(strcmp(name, "secrets-key") == 0 && size <= sizeof nvram.bytes);
    memcpy(nvram.bytes, from, size);
    nvram.size = size;
    return OK;
}

static Error remove_value(Device *d, const char *name)
{
    (void)d;
    (void)name;
    return ERROR_NVRAM_NO_VALUE;
}

static Error start_nvram(void);
static void stop_nvram(void) {}

static NvramDriver nvram_driver_here = {
    .common = { .part = { .name = "nvram" }, .type = "nvram", .start = start_nvram, .stop = stop_nvram },
    .get = get,
    .set = set,
    .remove = remove_value,
};

static Error start_nvram(void)
{
    return device_add(&nvram_driver_here.common, "a variable", NULL) ? OK : ERROR_NO_MEMORY;
}

/* ---- Help ---- */

/* What the file has now. NULL: no such key. */
static bool secret_is(const char *key, const char *expected)
{
    char got[80];
    Database *db = open_db(SECRETS, OPEN_READ);
    Error e = db_get_text(db, key, got, sizeof got, NULL);

    db_abandon(db);
    return e == OK ? expected && strcmp(got, expected) == 0 : e == ERROR_NOT_FOUND && !expected;
}

static bool is_saved(const char *name)
{
    char key[80];
    bool saved = false;

    snprintf(key, sizeof key, "%s/saved", name);
    return db_get_bool(known, key, &saved) == OK && saved;
}

#define SAVED(name)                \
    do {                           \
        WAIT_SOON(is_saved(name)); \
        CHECK(is_saved(name));     \
    } while (0)

/* The key comes and goes, or has another text, soon. */
#define SECRET_IS(key, expected)                \
    do {                                        \
        WAIT_SOON(secret_is(key, expected));    \
        CHECK(secret_is(key, expected));        \
    } while (0)

#define LOGGED(text)                  \
    do {                              \
        WAIT_SOON(logged(text) == 1); \
        CHECK(logged(text) == 1);     \
    } while (0)

/* The changes of one flush. value NULL: removed; "#5": a whole number. */
typedef struct {
    const char *key, *value;
} Pair;

static Error change(const Pair *pairs)
{
    DbChange changes[8] = { 0 };

    for (int i = 0; pairs[i].key; i++) {
        const char *value = pairs[i].value;

        changes[i].key = pairs[i].key;
        changes[i].action = value ? DB_SET : DB_REMOVE;
        if (value && *value == '#')
            changes[i].value = (DbValue){ .type = DB_INT, .integer = atoi(value + 1) };
        else if (value && strcmp(value, "{}") == 0)
            changes[i].value.type = DB_OBJECT;
        else if (value)
            changes[i].value = (DbValue){ .type = DB_TEXT, .text = (char *)value };
    }
    return update(KNOWN, changes);
}
#define CHANGE(...) change((const Pair[]){ __VA_ARGS__, { 0 } })

/* It has little room. */
static void forget_told(void)
{
    lock(&fake_lock);
    told[0] = '\0';
    unlock(&fake_lock);
}

static bool card_has(const char *text)
{
    size_t length = strlen(text), size = (size_t)cards[0].sectors * 512;

    for (size_t i = 0; i + length <= size; i++)
        if (cards[0].data[i] == text[0] && memcmp(cards[0].data + i, text, length) == 0)
            return true;
    return false;
}

/* ---- What the file had at the start ---- */

static const char at_start[] =
    "[mail]\npassword = \"" SECRET "-mail\"\n\n"
    "[wifi.home]\npassword = \"" SECRET "1\"\naddress = \"10.0.0.7\"\nprefix = 16\ngateway = \"10.0.0.1\"\n\n"
    "[wifi.cafe]\n\n"
    "[wifi.\"a/b~\\\"\xf0\x9f\x98\x80\"]\npassword = \"" SECRET "2\"\naddress = \"10.0.0.8\"\nlater = 5\n\n"
    "[wifi.number]\npassword = 5\n\n"
    "[wifi.half]\npassword = \"" SECRET "3\"\ngateway = \"10.0.0.1\"\n\n"
    "[wifi.far]\naddress = \"10.0.0.256\"\n\n"
    "[wifi.wide]\naddress = \"10.0.0.9\"\nprefix = 31\n\n"
    "[wifi.\"123456789012345678901234567890123\"]\n\n"
    "[wifi.\"two\\nlines\"]\n";

static void test_start(void)
{
    CALLED("on search "); /* only after the file was read */
    CHECK(strcmp(names_in(KNOWN), "home cafe " ODD_NAME " ") == 0);
    CHECK(is_saved("home") && is_saved("cafe") && is_saved(ODD_KEY) && state_is("home", "away"));
    CHECK(text_is(known, "home/address", "10.0.0.7") && int_of(known, "home/prefix") == 16);
    CHECK(text_is(known, "home/gateway", "10.0.0.1") && type_error(known, "home/name_server") == ERROR_NOT_FOUND);
    CHECK(type_error(known, "home/password") == ERROR_NOT_FOUND);
    CHECK(type_error(known, "cafe/address") == ERROR_NOT_FOUND && type_error(known, "cafe/prefix") == ERROR_NOT_FOUND);
    CHECK(int_of(known, ODD_KEY "/prefix") == 24);

    CHECK(logged("net: ERROR: " SECRETS ": the network wifi/number is ignored: its password isn't right\n") == 1);
    CHECK(logged("net: ERROR: " SECRETS ": the network wifi/half is ignored: its address isn't right\n") == 1);
    CHECK(logged("net: ERROR: " SECRETS ": the network wifi/far is ignored: its address isn't right\n") == 1);
    CHECK(logged("net: ERROR: " SECRETS ": the network wifi/wide is ignored: its prefix isn't right\n") == 1);
    CHECK(logged("net: ERROR: " SECRETS ": a network in wifi is ignored: its name isn't right\n") == 2);

    /* The strongest, with its own address, and then another with none. */
    hear("home", -40);
    hear(ODD_NAME, -50);
    hear("cafe", -60);
    pass_ms(4000);
    CALLED("stop join=home/" SECRET "1 ");
    CHECK(was_told("wifi=10.0.0.7/16 "));
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("join=" ODD_NAME "/" SECRET "2 ");
    CHECK(was_told("wifi=10.0.0.8/24 "));
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("join=cafe ");
    CHECK(was_told("wifi=automatic "));
    answer(OK);
    STATE("cafe", "connected");
    CHECK(is_saved("cafe"));
}

/* ---- Saving ---- */

static void test_saved_after_joining(void)
{
    forget_told();
    CHECK(add("work", SECRET "4") == OK);
    CALLED("left join=work/" SECRET "4 ");
    CHECK(!is_saved("work") && secret_is("wifi/work/password", NULL));
    answer(OK);
    SAVED("work");
    CHECK(state_is("work", "connected") && secret_is("wifi/work/password", SECRET "4"));
    CHECK(secret_is("wifi/work/address", NULL) && secret_is("wifi/work/prefix", NULL));

    /* One that fails never is. */
    CHECK(add("bad", SECRET "5") == OK);
    CALLED("left join=bad/" SECRET "5 ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("join=work/" SECRET "4 ");
    answer(OK);
    STATE("work", "connected");
    CHECK(state_is("bad", "failed") && !is_saved("bad") && secret_is("wifi/bad", NULL) && is_saved("work"));
    CHECK(forget("bad") == OK);
}

static void test_replaced_password(void)
{
    forget_told();
    /* Bad: the old one stays. */
    CHECK(add("work", SECRET "6") == OK);
    CALLED("left join=work/" SECRET "6 ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("join=work/" SECRET "4 ");
    answer(OK);
    STATE("work", "connected");
    CHECK(is_saved("work") && secret_is("wifi/work/password", SECRET "4"));

    CHECK(add("work", SECRET "7") == OK);
    CALLED("left join=work/" SECRET "7 ");
    CHECK(secret_is("wifi/work/password", SECRET "4"));
    answer(OK);
    SECRET_IS("wifi/work/password", SECRET "7");
    SAVED("work");

    /* Without one. */
    CHECK(CHANGE({ "work/password", "" }) == OK);
    CALLED("left join=work ");
    answer(OK);
    SECRET_IS("wifi/work/password", NULL);
    SAVED("work");
}

static void test_removed(void)
{
    forget_told();
    CHECK(forget("work") == OK);
    CALLED("left search ");
    SECRET_IS("wifi/work", NULL);

    /* Removed and new in the same flush: nothing of the old one is left. */
    CHECK(secret_is("wifi/home/address", "10.0.0.7"));
    CHECK(CHANGE({ "home", NULL }, { "home", "{}" }, { "home/password", SECRET "8" }) == OK);
    CALLED("stop join=home/" SECRET "8 ");
    CHECK(was_told("wifi=automatic "));
    SECRET_IS("wifi/home", NULL);
    answer(OK);
    SAVED("home");
    CHECK(secret_is("wifi/home/password", SECRET "8") && secret_is("wifi/home/address", NULL));
}

static void test_odd_name(void)
{
    forget_told();
    CHECK(secret_is("wifi/" ODD_KEY "/password", SECRET "2"));
    CHECK(forget(ODD_KEY) == OK);
    SECRET_IS("wifi/" ODD_KEY, NULL);
    join_new(ODD_KEY, SECRET "9", "left join=" ODD_NAME "/" SECRET "9 ");
    SAVED(ODD_KEY);
    CHECK(secret_is("wifi/" ODD_KEY "/password", SECRET "9"));
    CHECK(add("home", SECRET "8") == OK);
    CALLED("left join=home/" SECRET "8 ");
    answer(OK);
    STATE("home", "connected"); /* it was saved before, and is again after this */
    SAVED("home");
}

/* What isn't ours stays, also what couldn't be read. */
static void test_others(void)
{
    CHECK(secret_is("mail/password", SECRET "-mail") && secret_is("wifi/half/password", SECRET "3"));
    CHECK(!card_has(SECRET) && logged(SECRET) == 0);
}

/* ---- Fixed addresses. "home" is connected ---- */

static void test_refused(void)
{
    static const char *const wrong[] = { "", "x", "example.com", "localhost", "10.0.0", "10.0.0.256", "10.0.0.5:80",
                                         "::1", "0.0.0.0", "10.0.0.5 " };

    forget_told();
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        CHECK(CHANGE({ "home/address", wrong[i] }, { "home/prefix", "#24" }) == ERROR_BAD_REQUEST);
        if (*wrong[i])
            CHECK(CHANGE({ "home/address", "10.0.0.7" }, { "home/prefix", "#24" },
                         { i % 2 ? "home/gateway" : "home/name_server", wrong[i] }) == ERROR_BAD_REQUEST);
    }
    CHECK(CHANGE({ "home/address", "10.0.0.7" }) == ERROR_BAD_REQUEST); /* no prefix */
    CHECK(CHANGE({ "home/address", "10.0.0.7" }, { "home/prefix", "#0" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "home/address", "10.0.0.7" }, { "home/prefix", "#31" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "home/address", "10.0.0.7" }, { "home/prefix", "24" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "home/address", "#7" }, { "home/prefix", "#24" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "home/prefix", "#24" }) == ERROR_BAD_REQUEST); /* no address */
    CHECK(CHANGE({ "home/gateway", "10.0.0.1" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "home/automatic", "x" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "none/address", "10.0.0.7" }, { "none/prefix", "#24" }) == ERROR_NOT_FOUND);

    /* A wrong one of a new network joins nothing, and one wrong of two changes nothing. */
    CHECK(CHANGE({ "new", "{}" }, { "new/address", "10.0.0.7" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "home/address", "10.0.0.7" }, { "home/prefix", "#24" }, { "cafe/address", "x" }) ==
          ERROR_BAD_REQUEST);
    CHECK(type_error(known, "new") == ERROR_NOT_FOUND && type_error(known, "home/address") == ERROR_NOT_FOUND);
    thread_sleep(20);
    CHECK(was_told("") && was_called("") && is_saved("home"));
}

static void test_fixed(void)
{
    /* At once in the present network, without joining it again. Those of another are only for later. */
    CHECK(CHANGE({ "home/address", "10.0.0.7" }, { "home/prefix", "#24" }, { "home/gateway", "10.0.0.1" },
                 { "home/name_server", "9.9.9.9" }, { "cafe/address", "10.0.0.8" }, { "cafe/prefix", "#16" }) == OK);
    WAIT_SOON(tells("wifi=10.0.0.7/24 "));
    SAVED("home");
    SAVED("cafe");
    CHECK(was_told("wifi=10.0.0.7/24 ") && was_called("") && state_is("home", "connected"));
    CHECK(secret_is("wifi/home/address", "10.0.0.7") && secret_is("wifi/home/gateway", "10.0.0.1"));
    CHECK(secret_is("wifi/home/name_server", "9.9.9.9") && secret_is("wifi/home/password", SECRET "8"));
    CHECK(secret_is("wifi/cafe/address", "10.0.0.8") && secret_is("wifi/cafe/gateway", NULL));
    CHECK(text_is(known, "home/name_server", "9.9.9.9") && int_of(known, "cafe/prefix") == 16);

    /* The same again is no change. One key alone keeps the others. */
    CHECK(CHANGE({ "home/address", "10.0.0.7" }) == OK);
    CHECK(CHANGE({ "home/name_server", NULL }) == OK);
    SECRET_IS("wifi/home/name_server", NULL);
    CHECK(was_told("wifi=10.0.0.7/24 ") && type_error(known, "home/name_server") == ERROR_NOT_FOUND);
    CHECK(CHANGE({ "home/prefix", NULL }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE({ "home/address", NULL }, { "home/gateway", "10.0.0.2" }) == ERROR_BAD_REQUEST);
    SAVED("home");

    /* Each network has its own. */
    CHECK(CHANGE({ "cafe", "{}" }) == OK);
    CALLED("left join=cafe ");
    CHECK(was_told("wifi=10.0.0.8/16 ")); /* it was kept, though the network was added again */
    answer(OK);
    STATE("cafe", "connected");
    SAVED("cafe");
    CHECK(CHANGE({ "cafe/address", NULL }) == OK); /* and the prefix goes too */
    WAIT_SOON(tells("wifi=automatic "));
    CHECK(was_told("wifi=automatic ") && type_error(known, "cafe/prefix") == ERROR_NOT_FOUND);
    SECRET_IS("wifi/cafe/address", NULL);
    SAVED("cafe");
    CHECK(CHANGE({ "home/password", SECRET "8" }) == OK);
    CALLED("left join=home/" SECRET "8 ");
    CHECK(was_told("wifi=10.0.0.7/24 "));
    answer(OK);
    STATE("home", "connected");
    SAVED("home");

    /* All four taken away, as an editor does. */
    CHECK(CHANGE({ "home/address", NULL }, { "home/gateway", NULL }, { "home/prefix", NULL }) == OK);
    WAIT_SOON(tells("wifi=automatic "));
    CHECK(was_told("wifi=automatic "));
    SECRET_IS("wifi/home/address", NULL);
    SAVED("home");
}

/* With the network, in its first flush; and changed while it is being joined. */
static void test_fixed_and_new(void)
{
    CHECK(CHANGE({ "lab", "{}" }, { "lab/address", "10.0.0.9" }, { "lab/prefix", "#24" }) == OK);
    CALLED("left join=lab ");
    CHECK(was_told("wifi=10.0.0.9/24 ") && text_is(known, "lab/address", "10.0.0.9"));
    CHECK(CHANGE({ "lab/address", "10.0.0.10" }) == OK);
    WAIT_SOON(tells("wifi=10.0.0.10/24 "));
    CHECK(was_told("wifi=10.0.0.10/24 ") && !is_saved("lab") && secret_is("wifi/lab", NULL));
    answer(OK);
    SAVED("lab");
    CHECK(secret_is("wifi/lab/address", "10.0.0.10"));
}

/* The network's driver forgets the addresses when it restarts. */
static void test_restart(void)
{
    CHECK(driver_restart(&fake_driver.common) == OK);
    WAIT_SOON(tells("name=two-of-hearts ethernet=automatic wifi=10.0.0.10/24 "));
    CHECK(was_told("name=two-of-hearts ethernet=automatic wifi=10.0.0.10/24 "));
    CHECK(forget("lab") == OK);
    CALLED("left search ");
    SECRET_IS("wifi/lab", NULL);
    hear("home", -40);
    pass_ms(4000);
    CALLED("stop join=home/" SECRET "8 ");
    answer(OK);
    STATE("home", "connected");
}

/* ---- When it can't be saved. "home" is connected ---- */

static void test_full_card(void)
{
    static char piece[512];
    Stream *filler;

    forget_told();
    CHECK(stream_open("/sd/filler", OPEN_WRITE | OPEN_CREATE, &filler, 0) == OK);
    while (stream_write(filler, piece, sizeof piece, NULL, 0) == OK)
        ;
    CHECK(stream_close(filler) == OK);
    join_new("full", SECRET "a", "left join=full/" SECRET "a ");
    LOGGED("net: ERROR: Wi-Fi: full isn't saved: ");
    CHECK(!is_saved("full") && state_is("full", "connected") && secret_is("wifi/home/password", SECRET "8"));

    /* Only its next change tries again. */
    CHECK(remove_in("/sd", "filler") == OK);
    thread_sleep(20);
    CHECK(!is_saved("full"));
    CHECK(CHANGE({ "full/address", "10.0.0.11" }, { "full/prefix", "#24" }) == OK);
    SAVED("full");
    CHECK(secret_is("wifi/full/password", SECRET "a") && secret_is("wifi/full/address", "10.0.0.11"));
}

/* While it is being written: it is taken out again. */
static void test_removed_during_save(void)
{
    atomic_store(&cards[0].slow_writes, true);
    CHECK(add("brief", SECRET "b") == OK);
    CALLED("left join=brief/" SECRET "b ");
    answer(OK);
    STATE("brief", "connected");
    CHECK(forget("brief") == OK);
    atomic_store(&cards[0].slow_writes, false);
    CALLED("left search ");
    hear("home", -40);
    pass_ms(4000);
    CALLED("stop join=home/" SECRET "8 ");
    answer(OK);
    STATE("home", "connected");
    join_new("after", NULL, "left join=after ");
    SAVED("after"); /* so the thread has done all before it */
    CHECK(secret_is("wifi/brief", NULL) && logged("brief isn't") == 0);
}

static void test_card_out(void)
{
    card_out();
    CHECK(forget("cafe") == OK);
    LOGGED("net: ERROR: Wi-Fi: cafe isn't removed from " SECRETS ", and may be back at the next start: ");
    CHECK(type_error(known, "cafe") == ERROR_NOT_FOUND);
    card_in();
    CHECK(type_error(known, "cafe") == ERROR_NOT_FOUND);
}

/* From the start: with "no-card". */
static void test_no_card(void)
{
    CALLED("on ");
    CHECK(strcmp(names_in(KNOWN), "") == 0 && logged("can't be read") == 0);
    join_new("home", SECRET, "join=home/" SECRET " ");
    LOGGED("net: ERROR: Wi-Fi: home isn't saved: no card to save the settings on\n");
    CHECK(!is_saved("home") && state_is("home", "connected"));
    join_new("gone", NULL, "left join=gone ");
    WAIT_SOON(logged("net: ERROR: Wi-Fi: gone isn't saved: ") == 1);
    CHECK(forget("gone") == OK); /* no word about a next start: the file never had it */
    CALLED("left search ");

    card_in();
    thread_sleep(20);
    CHECK(!is_saved("home") && secret_is("wifi", NULL));
    CHECK(CHANGE({ "home/address", "10.0.0.7" }, { "home/prefix", "#24" }) == OK);
    SAVED("home");
    CHECK(secret_is("wifi/home/password", SECRET) && secret_is("wifi/home/address", "10.0.0.7"));
    CHECK(secret_is("wifi/gone", NULL) && logged("may be back") == 0 && !card_has(SECRET) && logged(SECRET) == 0);
}

static void test_stack(void)
{
    static ThreadInfo list[32];
    bool found = false;
    size_t count = threads_list(list, 32);

    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(list[i].name, "net-wifi") == 0) {
            found = true;
            log_info("test", "net-wifi used %u of the %u bytes of its stack", (unsigned)list[i].stack_used,
                     (unsigned)list[i].stack);
            CHECK(list[i].stack_used <= list[i].stack * 3 / 4);
        }
    CHECK(found);
}

void kernel_main(void)
{
    static Driver *const all[] = { &driver.common, &nvram_driver_here.common, &fake_driver.common,
                                   &wifi_fake_driver.common, NULL };
    bool with_card = strcmp(test_argument, "no-card") != 0;

    lock_init(&fake_lock);
    lock_init(&wifi_fake_lock);
    lock_init(&time_lock);
    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = with_card;
    resolver_init();
    modules_init();
    net_set_time(give_time);
    drivers_start(all);
    fs_start();
    if (with_card)
        put_file(SECRETS, at_start);
    known = open_db(KNOWN, OPEN_WRITE);
    settings_start();
    WAIT_SOON(tells("name=two-of-hearts ethernet=automatic "));
    CHECK(was_told("name=two-of-hearts ethernet=automatic "));
    if (with_card) {
        test_start();
        test_saved_after_joining();
        test_replaced_password();
        test_removed();
        test_odd_name();
        test_others();
        test_refused();
        test_fixed();
        test_fixed_and_new();
        test_restart();
        test_full_card();
        test_removed_during_save();
        test_card_out();
        test_others();
    } else {
        test_no_card();
    }
    test_stack();
    drivers_stop();
    CHECK(db_close(known) == OK);
    test_end();
}
