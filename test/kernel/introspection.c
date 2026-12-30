/* The operations of introspection.h, on parts that are all fake. */
#include "introspection.h"

#include "driver.h"
#include "log.h"
#include "test.h"

#define NAME_40 "a-name-of-40-characters-which-is-too-lon"
#define NAME_40_CUT "a-name-of-40-characters-whic..."
#define TEXT_50 "12345678901234567890123456789012345678901234567890"
#define TEXT_60 "123456789012345678901234567890123456789012345678901234567890"

/* ---- The module ---- */

typedef struct Item Item;
struct Item {
    unsigned first, second; /* always equal, for who holds the lock */
    Item *next;
};

static Lock module_lock;
static unsigned volume = 40;
static int level = -3;
static uint16_t port = 80;
static int64_t large = INT64_MIN;
static uint64_t larger = UINT64_MAX;
static bool on = true;
static char title[100] = "a door";
static const char *place;
static Error problem = ERROR_NO_ANSWER;
static uint64_t never;
static int color = 1, many_choices;
static Item *items, *wide_items;

static const char *const color_names[] = { "red", "green", "light blue", NULL };
static const char *const long_names[] = { TEXT_60, TEXT_60, TEXT_60, TEXT_60, TEXT_60, NULL };

static Error change_volume(const ValueData *data)
{
    if (data->unsigned_number == 13)
        return ERROR_NO_ANSWER;
    lock(&module_lock);
    volume = (unsigned)data->unsigned_number;
    unlock(&module_lock);
    return OK;
}

static const Value item_values[] = {
    { "first", VALUE_UNSIGNED, .offset = offsetof(Item, first) },
    { "second", VALUE_UNSIGNED, .offset = offsetof(Item, second) },
    { 0 },
};

#define FIELD(name) { name, VALUE_UNSIGNED, .offset = offsetof(Item, first) }
static const Value wide_values[] = {
    FIELD("0"), FIELD("1"), FIELD("2"), FIELD("3"), FIELD("4"), FIELD("5"), FIELD("6"),
    FIELD("7"), FIELD("8"), FIELD("9"), FIELD("10"), FIELD("11"), FIELD("12"), FIELD("13"),
    FIELD("14"), FIELD("15"), FIELD("16"), FIELD("17"), FIELD("18"), FIELD("19"), { 0 },
};

static const Value module_values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100, .normal_max = 90, .change = change_volume,
      .help = "in percent" },
    { "level", VALUE_INT, &level, .min = -5, .max = 5, .writable = true },
    { "port", VALUE_UNSIGNED16, &port, .normal_min = 1 },
    { "large", VALUE_INT64, .where = &large },
    { "larger", VALUE_UNSIGNED64, .where = &larger },
    { "on", VALUE_BOOL, &on, .writable = true },
    { "title", VALUE_TEXT, .where = title },
    { "place", VALUE_TEXT_POINTER, .where = &place },
    { "problem", VALUE_ERROR, .where = &problem },
    { "when", VALUE_TIME, .where = &never },
    { "color", VALUE_NAMED, &color, .names = color_names, .writable = true },
    { "many", VALUE_NAMED, &many_choices, .names = long_names },
    { "items", VALUE_LIST, &items, .next = offsetof(Item, next), .item = item_values,
      .help = "all of them" },
    { "wide", VALUE_LIST, &wide_items, .next = offsetof(Item, next), .item = wide_values },
    { NAME_40, VALUE_UNSIGNED, &volume, .help = TEXT_50 TEXT_50 TEXT_50 TEXT_50 },
    { 0 },
};
#define MODULE_VALUES 15 /* and then the ones of every part: */
#define COMMON_VALUES 6

static int runs;

static const Value eight_arguments[] = {
    { "a", .type = VALUE_UNSIGNED, .max = 9 }, { "b", .type = VALUE_BOOL },
    { "c", .type = VALUE_TEXT },               { "d", VALUE_NAMED, .names = color_names },
    { "e", .type = VALUE_INT },                { "f", .type = VALUE_ERROR },
    { "g", .type = VALUE_TEXT },               { "h", .type = VALUE_TEXT, .help = "the last" },
    { 0 },
};

static Error run_eight(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    runs++;
    snprintf(answer, size, "%d %s %s", (int)arguments[0].unsigned_number, arguments[2].text,
             arguments[7].text);
    return OK;
}

static Error run_simple(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    runs++;
    return OK;
}

static Error run_failing(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    snprintf(answer, size, "the paint is dry");
    return ERROR_NO_ANSWER;
}

static Error run_talking(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    snprintf(answer, size, TEXT_60 TEXT_60 TEXT_60 TEXT_60 TEXT_60);
    return OK;
}

static const Action module_actions[] = {
    { "eight", eight_arguments, "has them all", .run = run_eight },
    { "simple", .run = run_simple },
    { "fail", .run = run_failing },
    { "talk", .run = run_talking },
    { NAME_40, .run = run_simple, .help = TEXT_50 TEXT_50 TEXT_50 TEXT_50 },
    { 0 },
};
#define MODULE_ACTIONS 5

static Part module = {
    .name = "module", .lock = &module_lock, .values = module_values, .actions = module_actions
};
static Part long_part = { .name = NAME_40 };

/* ---- The drivers ---- */

static unsigned speed = 1;
static int starts;

static Error start(void)
{
    starts++;
    return OK;
}

static Error start_failing(void)
{
    return ERROR_NO_ANSWER;
}

static void stop(void)
{
}

static const Value driver_values[] = {
    { "speed", VALUE_UNSIGNED, &speed, .writable = true },
    { 0 },
};

static Driver good = {
    .part = { .name = "good", .values = driver_values }, .start = start, .stop = stop
};
static Driver bad = {
    .part = { .name = "bad", .values = driver_values }, .start = start_failing, .stop = stop
};
static Driver above = {
    .part = { .name = "above" }, .uses = &bad, .start = start, .stop = stop
};
static Driver *const list[] = { &good, &bad, &above, NULL };

/* ---- Asking ---- */

/* Each answer is followed by bytes that must stay. */
#define GUARDED(type) struct { type a; unsigned char guard[16]; }
static GUARDED(IntrospectionPart) part;
static GUARDED(IntrospectionValue) value;
static GUARDED(IntrospectionItem) item;
static GUARDED(IntrospectionAction) action;
static GUARDED(IntrospectionText) text;

static Error ask_guarded(uint32_t operation, const IntrospectionRequest *request, void *answer,
                         size_t size, const unsigned char guard[16])
{
    memset(answer, 0xa5, size + 16);
    Error e = introspect(INTROSPECTION_VERSION, operation, request, sizeof *request, answer, size);
    for (int i = 0; i < 16; i++)
        CHECK(guard[i] == 0xa5);
    return e;
}

/* ASK(VALUE, value, .part = "module", .number = 3) */
#define ASK(operation, answer, ...)                                                          \
    ask_guarded(INTROSPECTION_##operation, &(IntrospectionRequest){ __VA_ARGS__ }, &(answer), \
                sizeof (answer).a, (answer).guard)

static bool is_zero(const void *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if (((const char *)bytes)[i] != 0)
            return false;
    return true;
}

static bool same(const char *found, const char *expected)
{
    if (strcmp(found, expected) == 0)
        return true;
    test_print("found: ");
    test_print(found);
    test_print("\n");
    return false;
}

/* ---- Going through everything ---- */

/* 1 after an empty start, where the part pc-link comes before those of this test. */
static uint32_t first_part(void)
{
    return part_find("pc-link") ? 1 : 0;
}

static void test_parts(void)
{
    static const char *const names[] = { "module", NAME_40_CUT, "good", "bad", "above" };

    for (uint32_t i = 0; i < 5; i++) {
        CHECK(ASK(PART, part, .number = first_part() + i) == OK && same(part.a.name, names[i]));
        CHECK(part.a.is_driver == (i >= 2));
    }
    CHECK(ASK(PART, part, .part = "good", .number = 77) == OK && same(part.a.name, "good"));
    CHECK(ASK(PART, part, .part = NAME_40_CUT) == ERROR_NOT_FOUND);
    CHECK(ASK(PART, part, .number = first_part() + 5) == ERROR_NOT_FOUND &&
          is_zero(&part.a, sizeof part.a));
    CHECK(ASK(PART, part, .number = UINT32_MAX) == ERROR_NOT_FOUND);
    CHECK(ASK(PART, part, .part = "modul") == ERROR_NOT_FOUND);

    CHECK(ASK(PART, part, .part = "module") == OK && same(part.a.state, "working"));
    CHECK(same(part.a.error, "ok") && same(part.a.last_error, "ok") && same(part.a.cause, ""));
    CHECK(same(part.a.last_error_time, "never"));
    CHECK(!part.a.failed && part.a.errors == 0 && part.a.restarts == 0);

    CHECK(ASK(PART, part, .part = "bad") == OK && same(part.a.state, "failed"));
    CHECK(same(part.a.error, "not answering") && same(part.a.last_error, "not answering"));
    CHECK(strstr(part.a.last_error_time, " ago") != NULL && same(part.a.cause, ""));
    CHECK(part.a.failed == 1 && part.a.errors == 1);

    CHECK(ASK(PART, part, .part = "above") == OK && same(part.a.cause, "bad"));
    CHECK(part.a.failed == 1 && part.a.errors == 0);
}

static void test_all_values(void)
{
    for (uint32_t i = 0; i < MODULE_VALUES + COMMON_VALUES; i++) {
        static IntrospectionValue by_number;

        CHECK(ASK(VALUE, value, .part = "module", .number = i) == OK);
        if (i < MODULE_VALUES - 1)
            CHECK(same(value.a.field.name, module_values[i].name));
        if (i == MODULE_VALUES - 1)
            continue; /* its name was cut */
        by_number = value.a;
        IntrospectionRequest request = { .part = "module" };
        strcpy(request.name, by_number.field.name);
        CHECK(ask_guarded(INTROSPECTION_VALUE, &request, &value, sizeof value.a, value.guard) ==
              OK);
        CHECK(memcmp(&by_number, &value.a, sizeof by_number) == 0);
    }
    CHECK(ASK(VALUE, value, .part = "module", .number = MODULE_VALUES + COMMON_VALUES) ==
          ERROR_NOT_FOUND);
    CHECK(is_zero(&value.a, sizeof value.a));
    CHECK(ASK(VALUE, value, .part = "module", .name = "volum") == ERROR_NOT_FOUND);
    CHECK(ASK(VALUE, value, .part = "nobody", .name = "volume") == ERROR_NOT_FOUND);
    CHECK(ASK(VALUE, value, .name = "volume") == ERROR_NOT_FOUND);
}

static void test_all_actions(void)
{
    for (uint32_t i = 0; i < MODULE_ACTIONS - 1; i++) {
        CHECK(ASK(ACTION, action, .part = "module", .number = i) == OK);
        CHECK(same(action.a.name, module_actions[i].name));
    }
    CHECK(ASK(ACTION, action, .part = "module", .number = MODULE_ACTIONS) == ERROR_NOT_FOUND);
    CHECK(is_zero(&action.a, sizeof action.a));
    CHECK(ASK(ACTION, action, .part = "module", .name = "restart") == ERROR_NOT_FOUND);
    CHECK(ASK(ACTION, action, .part = "good", .number = 0) == OK && same(action.a.name, "restart"));

    CHECK(ASK(ACTION, action, .part = "module", .name = "simple") == OK);
    CHECK(action.a.arguments_count == 0 && same(action.a.help, ""));
    CHECK(ASK(ACTION, action, .part = "module", .name = "eight") == OK);
    CHECK(action.a.arguments_count == 8 && same(action.a.help, "has them all"));
    IntrospectionField *f = action.a.arguments;
    CHECK(same(f[0].name, "a") && f[0].type == INTROSPECTION_NUMBER && f[0].max == 9);
    CHECK(same(f[0].wanted, "a number from 0 to 9"));
    CHECK(f[3].type == INTROSPECTION_CHOICE && same(f[3].wanted, "red\ngreen\nlight blue"));
    CHECK(same(f[7].name, "h") && same(f[7].help, "the last"));
    CHECK(f[7].type == INTROSPECTION_TEXT);
}

/* ---- One value ---- */

static bool value_is(const char *name, uint32_t type, const char *expected, const char *wanted,
                     bool can_change)
{
    IntrospectionRequest request = { .part = "module" };

    strcpy(request.name, name);
    return ask_guarded(INTROSPECTION_VALUE, &request, &value, sizeof value.a, value.guard) == OK &&
           value.a.field.type == type && same(value.a.text, expected) &&
           same(value.a.field.wanted, wanted) && value.a.can_change == can_change &&
           value.a.field.reserved == 0;
}

static void test_types(void)
{
    CHECK(value_is("volume", INTROSPECTION_NUMBER, "40", "a number from 0 to 100", true));
    CHECK(value.a.field.min == 0 && value.a.field.max == 100);
    CHECK(same(value.a.field.help, "in percent"));
    CHECK(value_is("level", INTROSPECTION_NUMBER, "-3", "a number from -5 to 5", true));
    CHECK(value.a.field.min == -5 && value.a.field.max == 5 && same(value.a.field.help, ""));
    CHECK(value_is("port", INTROSPECTION_NUMBER, "80", "a number from 0 to 65535", false));
    CHECK(value.a.field.min == 0 && value.a.field.max == 0);
    CHECK(value_is("large", INTROSPECTION_NUMBER, "-9223372036854775808",
                   "a number from -9223372036854775808 to 9223372036854775807", false));
    CHECK(value_is("larger", INTROSPECTION_NUMBER, "18446744073709551615",
                   "a number from 0 to 18446744073709551615", false));
    CHECK(value_is("on", INTROSPECTION_BOOL, "yes", "yes or no", true));
    CHECK(value_is("title", INTROSPECTION_TEXT, "a door", "a text of at most 63 characters",
                   false));
    CHECK(value_is("place", INTROSPECTION_TEXT, "", "a text of at most 63 characters", false));
    CHECK(value_is("problem", INTROSPECTION_ERROR, "not answering", "the text of an error",
                   false));
    CHECK(value_is("when", INTROSPECTION_TIME, "never", "", false));
    CHECK(value_is("color", INTROSPECTION_CHOICE, "green", "red\ngreen\nlight blue", true));
    CHECK(value_is("items", INTROSPECTION_LIST, "", "", false));
    CHECK(value.a.normal == 1 && same(value.a.field.help, "all of them"));
}

static void test_normal(void)
{
    CHECK(ASK(VALUE, value, .part = "module", .name = "volume") == OK && value.a.normal == 1);
    CHECK(same(value.a.normal_limits, "normally at most 90"));
    volume = 91;
    CHECK(ASK(VALUE, value, .part = "module", .name = "volume") == OK && value.a.normal == 0);
    CHECK(same(value.a.normal_limits, "normally at most 90"));
    volume = 40;
    CHECK(ASK(VALUE, value, .part = "module", .name = "level") == OK && value.a.normal == 1);
    CHECK(same(value.a.normal_limits, ""));
}

static void test_cut(void)
{
    static const char help[] = TEXT_50 TEXT_50 "123456789012345678901234...";

    CHECK(ASK(VALUE, value, .part = "module", .number = MODULE_VALUES - 1) == OK);
    CHECK(same(value.a.field.name, NAME_40_CUT) && same(value.a.field.help, help));
    CHECK(ASK(ACTION, action, .part = "module", .number = MODULE_ACTIONS - 1) == OK);
    CHECK(same(action.a.name, NAME_40_CUT) && same(action.a.help, help));

    memset(title, 'x', sizeof title - 1);
    CHECK(ASK(VALUE, value, .part = "module", .name = "title") == OK);
    CHECK(strlen(value.a.text) == 63 && strcmp(value.a.text + 58, "xx...") == 0);
    strcpy(title, "a door");

    CHECK(ASK(VALUE, value, .part = "module", .name = "many") == OK);
    CHECK(strlen(value.a.field.wanted) == 255 && value.a.field.wanted[60] == '\n');
    CHECK(strcmp(value.a.field.wanted + 252, "...") == 0);

    CHECK(ASK(RUN, text, .part = "module", .name = "talk") == OK);
    CHECK(strlen(text.a.text) == 255 && strcmp(text.a.text + 252, "...") == 0);
}

/* ---- Lists ---- */

static bool item_is(uint32_t number, const char *expected)
{
    return ASK(ITEM, item, .part = "module", .name = "items", .item = number) == OK &&
           item.a.count == 2 && item.a.more == 0 && same(item.a.fields[0].name, "first") &&
           same(item.a.fields[1].name, "second") && same(item.a.fields[0].text, expected) &&
           same(item.a.fields[1].text, expected);
}

static void test_items(void)
{
    static Item second = { 8, 8, NULL }, first = { 7, 7, &second };
    Item *many = mem_alloc(1001 * sizeof *many);

    CHECK(ASK(ITEM, item, .part = "module", .name = "items") == ERROR_NOT_FOUND);
    items = &first;
    CHECK(item_is(0, "7") && item_is(1, "8"));
    CHECK(ASK(ITEM, item, .part = "module", .name = "items", .item = 2) == ERROR_NOT_FOUND);
    CHECK(is_zero(&item.a, sizeof item.a));
    /* The list by its number too. */
    CHECK(ASK(ITEM, item, .part = "module", .number = 12, .item = 1) == OK);
    CHECK(same(item.a.fields[0].text, "8"));
    CHECK(ASK(ITEM, item, .part = "module", .name = "volume") == ERROR_BAD_REQUEST);
    CHECK(ASK(ITEM, item, .part = "module", .name = "nothing") == ERROR_NOT_FOUND);

    wide_items = &first;
    CHECK(ASK(ITEM, item, .part = "module", .name = "wide") == OK);
    CHECK(item.a.count == 16 && item.a.more == 1 && same(item.a.fields[15].name, "15"));
    CHECK(same(item.a.fields[15].text, "7"));
    wide_items = NULL;

    CHECK(many != NULL);
    if (!many)
        return;
    for (unsigned i = 0; i < 1001; i++)
        many[i] = (Item){ i, i, i < 1000 ? &many[i + 1] : NULL };
    items = many;
    CHECK(item_is(999, "999"));
    CHECK(ASK(ITEM, item, .part = "module", .name = "items", .item = 1000) == ERROR_NOT_SUPPORTED);
    CHECK(ASK(ITEM, item, .part = "module", .name = "items", .item = UINT32_MAX) ==
          ERROR_NOT_SUPPORTED);
    items = NULL;
    mem_free(many);
}

/* ---- Changing and running ---- */

#define CHANGE(part_name, value_name, ...)                                                   \
    ASK(CHANGE, text, .part = part_name, .name = value_name, .texts_count = 1,               \
        .texts = { __VA_ARGS__ })

static void test_changes(void)
{
    CHECK(CHANGE("module", "volume", "55") == OK && same(text.a.text, "55") && volume == 55);
    CHECK(CHANGE("module", "color", "light blue") == OK && same(text.a.text, "light blue"));
    CHECK(color == 2 && CHANGE("module", "on", "false") == OK && same(text.a.text, "no") && !on);

    CHECK(CHANGE("module", "port", "1") == ERROR_NOT_SUPPORTED && port == 80);
    CHECK(same(text.a.text, "port can't be set"));
    CHECK(CHANGE("module", "items", "1") == ERROR_NOT_SUPPORTED);
    CHECK(CHANGE("module", "volume", "loud") == ERROR_BAD_REQUEST);
    CHECK(same(text.a.text, "volume must be a number from 0 to 100"));
    CHECK(CHANGE("module", "volume", "101") == ERROR_BAD_REQUEST);
    CHECK(same(text.a.text, "volume must be a number from 0 to 100"));
    CHECK(CHANGE("module", "volume", "13") == ERROR_NO_ANSWER);
    CHECK(same(text.a.text, "not answering") && volume == 55);
    CHECK(CHANGE("module", "nothing", "1") == ERROR_NOT_FOUND && same(text.a.text, ""));

    CHECK(ASK(CHANGE, text, .part = "module", .name = "volume") == ERROR_BAD_REQUEST);
    CHECK(same(text.a.text, "volume needs exactly one text"));
    CHECK(ASK(CHANGE, text, .part = "module", .name = "volume", .texts_count = 2,
              .texts = { "1", "2" }) == ERROR_BAD_REQUEST && volume == 55);

    CHECK(CHANGE("good", "speed", "9") == OK && speed == 9);
    CHECK(CHANGE("bad", "speed", "5") == ERROR_GONE && speed == 9 && text.a.text[0] != '\0');
}

static void test_running(void)
{
    runs = 0;
    CHECK(ASK(RUN, text, .part = "module", .name = "simple") == OK && runs == 1);
    CHECK(same(text.a.text, ""));
    CHECK(ASK(RUN, text, .part = "module", .number = 1) == OK && runs == 2);
    CHECK(ASK(RUN, text, .part = "module", .name = "eight", .texts_count = 8,
              .texts = { "5", "yes", "a door", "red", "-1", "ok", "", "end" }) == OK);
    CHECK(runs == 3 && same(text.a.text, "5 a door end"));

    CHECK(ASK(RUN, text, .part = "module", .name = "eight", .texts_count = 8,
              .texts = { "10", "yes", "a door", "red", "-1", "ok", "", "end" }) ==
          ERROR_BAD_REQUEST);
    CHECK(same(text.a.text, "a must be a number from 0 to 9"));
    CHECK(ASK(RUN, text, .part = "module", .name = "eight", .texts_count = 1, .texts = { "5" }) ==
          ERROR_BAD_REQUEST);
    CHECK(same(text.a.text, "eight needs 8 arguments, not 1: a, b, c, d, e, f, g, h"));
    CHECK(runs == 3);

    CHECK(ASK(RUN, text, .part = "module", .name = "fail") == ERROR_NO_ANSWER);
    CHECK(same(text.a.text, "the paint is dry"));
    CHECK(ASK(RUN, text, .part = "module", .name = "nothing") == ERROR_NOT_FOUND);

    CHECK(starts == 1 && ASK(RUN, text, .part = "good", .name = "restart") == OK && starts == 2);
    CHECK(ASK(PART, part, .part = "good") == OK && part.a.restarts == 1);
}

/* ---- Requests that are wrong ---- */

static Error ask_sizes(uint32_t operation, const void *request, size_t request_size,
                       size_t answer_size)
{
    return introspect(INTROSPECTION_VERSION, operation, request, request_size, &value,
                      answer_size);
}

static void test_wrong_requests(void)
{
    IntrospectionRequest request = { .part = "module", .name = "volume" };

    memset(&value, 0xa5, sizeof value);
    CHECK(introspect(INTROSPECTION_VERSION + 1, INTROSPECTION_VALUE, &request, sizeof request,
                     &value, sizeof value.a) == ERROR_OTHER_VERSION);
    CHECK(introspect(0, 77, NULL, 100000, &value, 1) == ERROR_OTHER_VERSION);
    for (size_t i = 0; i < sizeof value; i++)
        CHECK(((unsigned char *)&value)[i] == 0xa5);

    CHECK(ask_sizes(0, &request, sizeof request, sizeof value.a) == ERROR_BAD_REQUEST);
    CHECK(is_zero(&value.a, sizeof value.a) && value.guard[0] == 0xa5);
    CHECK(ask_sizes(7, &request, sizeof request, sizeof value.a) == ERROR_BAD_REQUEST);
    CHECK(ask_sizes(UINT32_MAX, &request, sizeof request, 0) == ERROR_BAD_REQUEST);
    CHECK(introspect_answer_size(0) == 0 && introspect_answer_size(7) == 0);
    CHECK(introspect_answer_size(UINT32_MAX) == 0);
    CHECK(introspect_answer_size(INTROSPECTION_RUN) == sizeof(IntrospectionText));

    CHECK(ask_sizes(INTROSPECTION_VALUE, &request, sizeof request, sizeof value.a - 1) ==
          ERROR_BAD_REQUEST);
    CHECK(ask_sizes(INTROSPECTION_VALUE, &request, sizeof request, sizeof value.a + 1) ==
          ERROR_BAD_REQUEST);
    CHECK(ask_sizes(INTROSPECTION_VALUE, &request, sizeof request, 0) == ERROR_BAD_REQUEST);
    CHECK(ask_sizes(INTROSPECTION_VALUE, &request, sizeof request + 1, sizeof value.a) ==
          ERROR_BAD_REQUEST);
    CHECK(introspect(INTROSPECTION_VERSION, INTROSPECTION_VALUE, &request, sizeof request,
                     (char *)&value + 1, sizeof value.a) == ERROR_BAD_REQUEST);

    /* Without the texts, and with nothing at all. */
    CHECK(ask_sizes(INTROSPECTION_VALUE, &request, offsetof(IntrospectionRequest, texts),
                    sizeof value.a) == OK && same(value.a.field.name, "volume"));
    CHECK(introspect(INTROSPECTION_VERSION, INTROSPECTION_PART, NULL, 0, &part, sizeof part.a) ==
          OK && same(part.a.name, first_part() == 0 ? "module" : "pc-link"));

    request.texts_count = 9;
    CHECK(ask_sizes(INTROSPECTION_VALUE, &request, sizeof request, sizeof value.a) ==
          ERROR_BAD_REQUEST);
    request.texts_count = 0;
    char *const texts[] = { request.part, request.name, request.texts[0], request.texts[7] };
    for (int i = 0; i < 4; i++) {
        size_t size = i < 2 ? sizeof request.part : sizeof request.texts[0];

        request = (IntrospectionRequest){ .part = "module", .name = "volume" };
        memset(texts[i], 'x', size);
        CHECK(ask_sizes(INTROSPECTION_VALUE, &request, sizeof request, sizeof value.a) ==
              ERROR_BAD_REQUEST);
        CHECK(is_zero(&value.a, sizeof value.a));
    }
}

/* ---- Several threads ---- */

static atomic_bool threads_go_on;
static atomic_int threads_ended, halves, answers;

/* The sleeps: see test/kernel/part-values.c. */
static void write_pairs(void *arg)
{
    Item *pair = arg;

    while (atomic_load(&threads_go_on)) {
        lock(&module_lock);
        pair->first++;
        thread_sleep(1);
        pair->second++;
        items = items == pair ? pair->next : pair;
        unlock(&module_lock);
        thread_sleep(1);
    }
    atomic_fetch_add(&threads_ended, 1);
}

static void read_pairs(void *arg)
{
    static const IntrospectionRequest request = { .part = "module", .name = "items" };
    IntrospectionItem *mine = arg;

    while (atomic_load(&threads_go_on)) {
        if (introspect(INTROSPECTION_VERSION, INTROSPECTION_ITEM, &request, sizeof request, mine,
                       sizeof *mine) != OK ||
            strcmp(mine->fields[0].text, mine->fields[1].text) != 0)
            atomic_fetch_add(&halves, 1);
        atomic_fetch_add(&answers, 1);
        thread_sleep(1);
    }
    atomic_fetch_add(&threads_ended, 1);
}

static void test_threads(void)
{
    static Item second = { 5, 5, NULL }, first = { 0, 0, &second };
    static IntrospectionItem found[2];

    items = &first;
    atomic_store(&threads_go_on, true);
    CHECK(thread_create("writer", write_pairs, &first, 4096, PRIORITY_NORMAL) != NULL);
    for (int i = 0; i < 2; i++)
        CHECK(thread_create("reader", read_pairs, &found[i], 16384, PRIORITY_NORMAL) != NULL);
    thread_sleep(200);
    WAIT_SOON(atomic_load(&answers) > 10);
    atomic_store(&threads_go_on, false);
    WAIT_SOON(atomic_load(&threads_ended) == 3);
    CHECK(atomic_load(&threads_ended) == 3);
    CHECK(atomic_load(&answers) > 10 && atomic_load(&halves) == 0);
    items = NULL;
}

/* The last one: there is no way back. */
static void test_crashed(void)
{
    log_drain(); /* from here on test_print doesn't wait for the lines */
    parts_crashed();
    CHECK(ASK(PART, part) == ERROR_NOT_SUPPORTED && is_zero(&part.a, sizeof part.a));
    CHECK(CHANGE("module", "level", "1") == ERROR_NOT_SUPPORTED && level == -3);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    part_register(&module);
    part_register(&long_part);
    drivers_start(list);

    test_parts();
    test_all_values();
    test_all_actions();
    test_types();
    test_normal();
    test_cut();
    test_items();
    test_changes();
    test_running();
    test_wrong_requests();
    test_threads();
    test_crashed();
    test_end();
}
