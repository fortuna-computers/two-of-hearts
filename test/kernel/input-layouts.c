/* The layouts of the keyboard, the dead keys and the names of the keys. */
#include "input/key.h"

#include "test.h"
#include "utilities/utf8.h"

enum { A = 4, C = 6, E = 8, X = 27, DIGIT_1 = 30, DIGIT_2, DIGIT_5 = 34, ENTER = 40, SPACE = 44,
       MINUS = 45, BRACKET = 47, SEMICOLON = 51, QUOTE, GRAVE, COMMA, CAPS_LOCK = 57, F1,
       SCROLL_LOCK = 71, RIGHT = 79, NUM_LOCK = 83, PAD_1 = 89, PAD_5 = 93, PAD_POINT = 99,
       BESIDE_SHIFT = 100, PAD_COMMA = 133, ABNT2_SLASH = 135, CTRL = 224, SHIFT, ALT, WINDOWS,
       RIGHT_CTRL, RIGHT_SHIFT, RIGHT_ALT, RIGHT_WINDOWS };

#define SHIFTED LAYOUT_MOD_LSHIFT
#define ALTGR LAYOUT_MOD_RALT
#define NUM LAYOUT_LOCK_NUM
#define CAPS LAYOUT_LOCK_CAPS

static DeadKey dead;

/* The layout, or US after a failed check. */
static const KeyLayout *layout_of(const char *setting)
{
    const KeyLayout *layout = layout_find(setting);

    CHECK(layout != NULL);
    return layout != NULL ? layout : layout_at(0);
}

static uint32_t press(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks)
{
    return key_character(layout, &dead, key, held, locks);
}

/* The keys from first on give these characters. */
static void check_row(const KeyLayout *layout, uint16_t first, unsigned held, const char *wanted,
                      int line)
{
    for (const char *at = wanted; *at != '\0'; first++) {
        uint32_t character;

        at += utf8_decode(at, strlen(at), &character);
        test_check(press(layout, first, held, NUM) == character, __FILE__, line, wanted);
    }
}

#define ROW(layout, first, held, wanted) check_row(layout, first, held, wanted, __LINE__)

static void check_name(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks,
                       const char *wanted, int line)
{
    char name[KEY_NAME_SIZE] = "";

    test_check(key_name(layout, key, held, locks, name) && strcmp(name, wanted) == 0, __FILE__,
               line, wanted);
}

#define NAME(layout, key, held, locks, wanted) check_name(layout, key, held, locks, wanted, __LINE__)

static void test_find(void)
{
    static const char *const settings[] = { "us", "us-intl", "br", "gb", "de", "fr", "es", "it",
                                            "pt" };
    size_t count = sizeof settings / sizeof settings[0];

    for (size_t i = 0; i < count; i++) {
        const KeyLayout *layout = layout_of(settings[i]);

        CHECK(layout == layout_at(i));
        CHECK(strcmp(layout->setting, settings[i]) == 0 && layout->name[0] != '\0');
        CHECK(layout->has_altgr == (i != 0));
    }
    CHECK(layout_at(count) == NULL && layout_at(SIZE_MAX) == NULL);
    CHECK(strcmp(layout_of("us-intl")->name, "US International") == 0);
    CHECK(layout_find("xx") == NULL && layout_find("") == NULL && layout_find("US") == NULL);
}

static void test_us(void)
{
    const KeyLayout *us = layout_of("us");
    bool typed[128] = { false };

    ROW(us, A, 0, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(us, SPACE, 0, " -=[]\\\\;'`,./");
    ROW(us, A, SHIFTED, "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()");
    ROW(us, SPACE, LAYOUT_MOD_RSHIFT, " _+{}||:\"~<>?");
    ROW(us, 84, 0, "/*-+");
    ROW(us, PAD_1, 0, "1234567890.");
    ROW(us, BESIDE_SHIFT, 0, "<");
    ROW(us, 103, 0, "=");

    for (uint16_t key = 0; key < 256; key++)
        for (int shift = 0; shift < 2; shift++) {
            uint32_t character = press(us, key, shift ? SHIFTED : 0, NUM);

            CHECK(character == 0 || (character >= ' ' && character < 0x7f));
            typed[character % 128] = true;
        }
    for (int character = ' '; character < 0x7f; character++)
        CHECK(typed[character]);
}

/* What is printed on the keyboards of each country. */
static void test_others(void)
{
    const KeyLayout *layout = layout_of("us-intl");
    ROW(layout, A, 0, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(layout, A, ALTGR, "á");
    ROW(layout, COMMA, ALTGR, "ç");

    layout = layout_of("br");
    ROW(layout, A, 0, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(layout, SEMICOLON, 0, "ç");
    ROW(layout, SEMICOLON, SHIFTED, "Ç");
    ROW(layout, GRAVE, 0, "',.;");
    ROW(layout, ABNT2_SLASH, 0, "/");
    ROW(layout, ABNT2_SLASH, SHIFTED, "?");
    ROW(layout, PAD_POINT, 0, ",");

    layout = layout_of("gb");
    ROW(layout, A, 0, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(layout, DIGIT_1, SHIFTED, "!\"£$%^&*()");
    ROW(layout, 50, 0, "#");

    layout = layout_of("de");
    ROW(layout, A, 0, "abcdefghijklmnopqrstuvwxzy1234567890");
    ROW(layout, MINUS, 0, "ß");
    ROW(layout, BRACKET, 0, "ü+");
    ROW(layout, SEMICOLON, 0, "öä");

    layout = layout_of("fr");
    ROW(layout, A, 0, "qbcdefghijkl,noparstuvzxyw&é\"'(-è_çà");
    ROW(layout, DIGIT_1, SHIFTED, "1234567890");
    ROW(layout, SEMICOLON, 0, "mù");

    layout = layout_of("es");
    ROW(layout, A, 0, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(layout, SEMICOLON, 0, "ñ");
    ROW(layout, SEMICOLON, SHIFTED, "Ñ");

    layout = layout_of("it");
    ROW(layout, A, 0, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(layout, SEMICOLON, 0, "òà");

    layout = layout_of("pt");
    ROW(layout, A, 0, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(layout, SEMICOLON, 0, "çº");
}

static void test_caps_lock(void)
{
    const KeyLayout *us = layout_of("us"), *br = layout_of("br");

    CHECK(press(us, A, 0, CAPS) == 'A' && press(us, A, SHIFTED, CAPS) == 'a');
    CHECK(press(us, DIGIT_1, 0, CAPS) == '1' && press(us, DIGIT_1, SHIFTED, CAPS) == '!');
    CHECK(press(us, A, 0, LAYOUT_LOCK_SCROLL | NUM) == 'a');
    CHECK(press(br, SEMICOLON, 0, CAPS) == 0xc7);       /* Ç */
    CHECK(press(br, SEMICOLON, SHIFTED, CAPS) == 0xe7); /* ç */
    CHECK(press(layout_of("us-intl"), E, ALTGR, CAPS) == 0xc9); /* É */
}

/* With the right Alt. */
static void test_third(void)
{
    const uint32_t euro = 0x20ac;

    CHECK(press(layout_of("us-intl"), DIGIT_5, ALTGR, 0) == euro);
    CHECK(press(layout_of("de"), E, ALTGR, 0) == euro);
    CHECK(press(layout_of("fr"), E, ALTGR, 0) == euro);
    CHECK(press(layout_of("es"), E, ALTGR, 0) == euro);
    CHECK(press(layout_of("it"), E, ALTGR, 0) == euro);
    CHECK(press(layout_of("pt"), E, ALTGR, 0) == euro);
    CHECK(press(layout_of("us"), E, ALTGR, 0) == 0); /* only another Alt there */
}

static void test_shortcuts(void)
{
    static const unsigned held[] = { LAYOUT_MOD_LCTRL, LAYOUT_MOD_RCTRL, LAYOUT_MOD_LALT,
                                     LAYOUT_MOD_LSUPER, LAYOUT_MOD_RSUPER };

    for (size_t i = 0; i < sizeof held / sizeof held[0]; i++) {
        CHECK(press(layout_of("us"), A, held[i], 0) == 0);
        CHECK(press(layout_of("de"), E, held[i] | ALTGR, 0) == 0);
        CHECK(press(layout_of("us-intl"), QUOTE, held[i], 0) == 0 && dead.waiting == 0);
    }
}

static void test_dead_keys(void)
{
    const KeyLayout *intl = layout_of("us-intl");
    static const uint16_t leaves[] = { SHIFT, RIGHT_SHIFT, CTRL, ALT, WINDOWS, RIGHT_CTRL,
                                       RIGHT_ALT, RIGHT_WINDOWS, CAPS_LOCK, SCROLL_LOCK, NUM_LOCK };
    static const uint16_t drops[] = { RIGHT, F1, ENTER, 42, 76, 0, 232, 65535 };

#define DEAD(key, held) CHECK(press(intl, key, held, 0) == 0 && dead.waiting != 0)
    DEAD(QUOTE, 0);
    CHECK(press(intl, A, 0, 0) == 0xe1); /* á */
    CHECK(press(intl, A, 0, 0) == 'a');
    DEAD(QUOTE, 0);
    CHECK(press(intl, A, 0, CAPS) == 0xc1); /* Á */
    DEAD(QUOTE, 0);
    CHECK(press(intl, C, 0, 0) == 0xe7); /* ç */
    DEAD(QUOTE, 0);
    CHECK(press(intl, SPACE, 0, 0) == '\'');
    DEAD(QUOTE, 0);
    CHECK(press(intl, QUOTE, 0, 0) == 0xb4 && dead.waiting == 0); /* twice: the accent, ´ */
    DEAD(QUOTE, 0);
    CHECK(press(intl, X, 0, 0) == 'x' && dead.waiting == 0);
    DEAD(QUOTE, 0);
    DEAD(GRAVE, 0); /* the second one takes its place */
    CHECK(press(intl, A, 0, 0) == 0xe0); /* à */
    DEAD(QUOTE, SHIFTED);
    CHECK(press(intl, A, 0, 0) == 0xe4); /* ä */

    for (size_t i = 0; i < sizeof leaves / sizeof leaves[0]; i++) {
        DEAD(QUOTE, 0);
        DEAD(leaves[i], leaves[i] >= CTRL ? 1u << (leaves[i] - CTRL) : 0);
        CHECK(press(intl, A, SHIFTED, 0) == 0xc1); /* Á */
    }
    for (size_t i = 0; i < sizeof drops / sizeof drops[0]; i++) {
        DEAD(QUOTE, 0);
        CHECK(press(intl, drops[i], 0, 0) == 0 && dead.waiting == 0);
    }
    DEAD(QUOTE, 0);
    CHECK(press(intl, A, LAYOUT_MOD_LCTRL, 0) == 0 && press(intl, A, 0, 0) == 'a');
#undef DEAD
}

static void test_pad(void)
{
    static const char *const digits[] = { "K1", "K2", "K3", "K4", "K5", "K6", "K7", "K8", "K9",
                                          "K0", "K." };
    static const char *const others[] = { "ED", "DN", "PD", "LT", "K5", "RT", "HM", "UP", "PU",
                                          "IN", "DL" };
    const KeyLayout *us = layout_of("us");

    for (uint16_t i = 0; i <= PAD_POINT - PAD_1; i++) {
        uint16_t key = PAD_1 + i;

        NAME(us, key, 0, NUM, digits[i]);
        CHECK(press(us, key, 0, NUM) == (uint32_t)"1234567890."[i]);
        NAME(us, key, 0, CAPS, others[i]);
        CHECK(press(us, key, 0, CAPS) == 0);
        NAME(us, key, SHIFTED, NUM, others[i]);
        NAME(us, key, LAYOUT_MOD_RSHIFT, 0, others[i]);
        CHECK(press(us, key, SHIFTED, NUM) == 0 && press(us, key, SHIFTED, 0) == 0);
    }
    NAME(us, PAD_5, LAYOUT_MOD_LCTRL, NUM, "K5");
}

/* The names that no layout changes, from the first key on. */
static const struct {
    uint16_t first;
    const char *names; /* with a space after each */
} fixed[] = {
    { 40, "EN ES BS TB SP " },
    { 57, "CL F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 F11 F12 PS SL PB IN HM PU DL ED PD RT LT DN UP NL "
          "KD KX KM KP KE K1 K2 K3 K4 K5 K6 K7 K8 K9 K0 K. " },
    { 101, "MN " },
    { 103, "K= F13 F14 F15 F16 F17 F18 F19 F20 F21 F22 F23 F24 " },
    { PAD_COMMA, "K, " },
    { CTRL, "LC LS LA LW RC RS RA RW " },
};

static void test_fixed_names(void)
{
    static char seen[256][KEY_NAME_SIZE];
    size_t count = 0;

    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
        uint16_t key = fixed[i].first;

        for (const char *at = fixed[i].names; *at != '\0'; key++) {
            size_t length = strcspn(at, " ");
            char wanted[KEY_NAME_SIZE] = "";

            memcpy(wanted, at, length);
            at += length + 1;
            for (size_t l = 0; layout_at(l) != NULL; l++)
                NAME(layout_at(l), key, 0, NUM, wanted);
            for (size_t j = 0; j < count; j++)
                CHECK(strcmp(seen[j], wanted) != 0);
            strcpy(seen[count++], wanted);
        }
    }
    CHECK(count == 5 + 43 + 1 + 13 + 1 + 8);
}

static void test_names(void)
{
    const KeyLayout *us = layout_of("us"), *intl = layout_of("us-intl"), *br = layout_of("br");
    static const uint16_t nameless[] = { 0, 1, 2, 3, 102, 116, 127, 128, 129, 134, ABNT2_SLASH, 136,
                                         223, 232, 255, 256 + A, 65535 };
    char name[KEY_NAME_SIZE];

    NAME(us, A, 0, 0, "A");
    NAME(us, A, SHIFTED, CAPS, "A");
    NAME(us, A, LAYOUT_MOD_LCTRL, 0, "A");
    NAME(us, DIGIT_1, SHIFTED, 0, "1");
    NAME(us, MINUS, 0, 0, "-");
    NAME(us, 46, 0, 0, "=");
    NAME(layout_of("de"), 48, 0, 0, "+");
    NAME(layout_of("fr"), A, 0, 0, "Q");
    NAME(layout_of("fr"), 50, 0, 0, "*");
    NAME(layout_of("fr"), DIGIT_2, 0, 0, "É");
    NAME(layout_of("de"), MINUS, 0, 0, "ß"); /* it has no capital in Latin-1 */
    NAME(br, SEMICOLON, 0, 0, "Ç");
    NAME(br, ABNT2_SLASH, 0, 0, "/");

    /* A dead key: its accent, as with a space. */
    NAME(intl, QUOTE, 0, 0, "'");
    NAME(intl, GRAVE, SHIFTED, 0, "`");
    NAME(br, QUOTE, 0, 0, "~");

    for (size_t i = 0; i < sizeof nameless / sizeof nameless[0]; i++)
        CHECK(!key_name(us, nameless[i], 0, NUM, name));

    /* A name of one character is what is printed on the key; the others have two or three, and
     * begin with a capital letter. */
    for (size_t l = 0; layout_at(l) != NULL; l++)
        for (uint16_t key = 0; key < 256; key++)
            if (key_name(layout_at(l), key, 0, NUM, name)) {
                size_t length = strlen(name);

                CHECK(utf8_valid(name, length) && strcmp(name, "?") != 0);
                if (utf8_size(name[0]) != length)
                    CHECK(length <= 3 && name[0] >= 'A' && name[0] <= 'Z');
            }
}

static void test_compose_table(void)
{
    CHECK(layout_compose_count == 524);
    for (size_t i = 0; i < layout_compose_count; i++) {
        const LayoutCompose *c = &layout_compose_table[i];

        CHECK(layout_is_dead(c->mark) && c->result != 0);
        CHECK(layout_compose(c->mark, c->base) == c->result);
        if (i > 0)
            CHECK(c[-1].mark < c->mark || (c[-1].mark == c->mark && c[-1].base < c->base));
    }
    CHECK(layout_compose(0x0301, 'x') == 0 && layout_compose(0, 'a') == 0);
}

void kernel_main(void)
{
    test_find();
    test_us();
    test_others();
    test_caps_lock();
    test_third();
    test_shortcuts();
    test_dead_keys();
    test_pad();
    test_fixed_names();
    test_names();
    test_compose_table();
    test_end();
}
