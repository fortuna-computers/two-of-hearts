/* From the movements of keys to what they mean. */
#include "input/layout.h"
#include "internal.h"
#include "kernel.h"
#include "test.h"

enum { A = 4, B = 5, E = 8, H = 11, Q = 20, Z = 29, ENTER = 40, SPACE = 44, SEMICOLON = 51, QUOTE,
       CAPS_LOCK = 57, F1, LEFT = 80, NUM_LOCK = 83, PAD_1 = 89, PAD_5 = 93, PAD_7 = 95, PAD_POINT = 99,
       ABNT2_SLASH = 135,
       CTRL = 224, SHIFT, ALT, GUI, RIGHT_CTRL, RIGHT_SHIFT, RIGHT_ALT };

static KeyboardParser parser;
static const char one[1], two[1]; /* two keyboards */
static uint64_t now;

/* What it gives, or 0. */
static KshellKey move_on(const void *keyboard, uint16_t key, bool pressed)
{
    KshellKey out;

    return keyboard_parse(&parser, keyboard, key, pressed, now, &out) ? out : 0;
}

static KshellKey press(uint16_t key)
{
    return move_on(one, key, true);
}

static void release(uint16_t key)
{
    CHECK(move_on(one, key, false) == 0);
}

static KshellKey tap(uint16_t key)
{
    KshellKey got = press(key);

    release(key);
    return got;
}

static KshellKey wait_us(uint64_t us)
{
    KshellKey out;

    now += us;
    return keyboard_parse_time(&parser, now, &out) ? out : 0;
}

/* The keys from first on give these characters. */
static void check_row(uint16_t first, const char *wanted, int line)
{
    for (; *wanted; wanted++)
        test_check(tap(first++) == (KshellKey)*wanted, __FILE__, line, wanted);
}

#define ROW(first, wanted) check_row(first, wanted, __LINE__)

/* The number pad when it doesn't give digits. */
static void check_pad_moves(void)
{
    static const KshellKey moves[] = { KEY_END, KEY_DOWN, KEY_PAGE_DOWN, KEY_LEFT, 0, KEY_RIGHT,
                                       KEY_HOME, KEY_UP, KEY_PAGE_UP, 0, KEY_DELETE };

    for (uint16_t i = 0; i <= PAD_POINT - PAD_1; i++)
        CHECK(tap(PAD_1 + i) == moves[i]);
}

static void test_layout(void)
{
    static const KshellKey others[] = { KEY_HOME, KEY_PAGE_UP, KEY_DELETE, KEY_END, KEY_PAGE_DOWN,
                                        KEY_RIGHT, KEY_LEFT, KEY_DOWN, KEY_UP };

    ROW(A, "abcdefghijklmnopqrstuvwxyz1234567890");
    ROW(44, " -=[]\\\\;'`,./");
    ROW(84, "/*-+");
    ROW(PAD_1, "1234567890.<");
    ROW(103, "=");
    for (int shift = 0; shift < 2; shift++) {
        CHECK(tap(ENTER) == KEY_ENTER && tap(41) == KEY_ESCAPE && tap(42) == KEY_BACKSPACE &&
              tap(43) == KEY_TAB && tap(88) == KEY_ENTER);
        for (uint16_t i = 0; i < 9; i++)
            CHECK(tap(74 + i) == others[i]);
        CHECK(shift ? true : press(SHIFT) == 0);
    }
    ROW(A, "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()");
    ROW(44, " _+{}||:\"~<>?");
    ROW(84, "/*-+");
    CHECK(tap(100) == '>');
    check_pad_moves(); /* with Shift, as with Num Lock off */
    release(SHIFT);

    for (uint16_t key = F1; key < 74; key++) /* F1 to F12, Print Screen, ... */
        CHECK(tap(key) == 0);
    CHECK(tap(101) == 0 && tap(104) == 0 && tap(231) == 0 && tap(65535) == 0);
}

static void test_modifiers(void)
{
    press(RIGHT_SHIFT);
    CHECK(tap(A) == 'A');
    press(SHIFT);
    release(RIGHT_SHIFT);
    CHECK(tap(A) == 'A'); /* the other one is still held */
    release(SHIFT);
    CHECK(tap(A) == 'a');

    CHECK(tap(CAPS_LOCK) == 0 && parser.locks == (LAYOUT_LOCK_NUM | LAYOUT_LOCK_CAPS));
    CHECK(tap(A) == 'A' && tap(30) == '1');
    press(SHIFT);
    CHECK(tap(A) == 'a' && tap(30) == '!');
    release(SHIFT);
    CHECK(tap(CAPS_LOCK) == 0 && parser.locks == LAYOUT_LOCK_NUM);
    CHECK(tap(A) == 'a');

    press(CTRL);
    CHECK(tap(A) == 1 && tap(Z) == 26 && tap(H) == 8);
    CHECK(tap(30) == 0 && tap(LEFT) == KEY_LEFT);
    press(SHIFT);
    CHECK(tap(A) == 1);
    release(SHIFT);
    release(CTRL);
    press(RIGHT_CTRL);
    CHECK(tap(A) == 1);
    release(RIGHT_CTRL);
    for (uint16_t key = ALT; key <= RIGHT_ALT; key += RIGHT_ALT - ALT) {
        press(key);
        CHECK(tap(A) == 0 && tap(30) == 0 && tap(ENTER) == KEY_ENTER);
        release(key);
    }
}

static void test_repeat(void)
{
    CHECK(wait_us(10000000) == 0);
    CHECK(press(A) == 'a');
    CHECK(press(A) == 0); /* it was already down */
    CHECK(wait_us(499999) == 0);
    CHECK(wait_us(1) == 'a');
    CHECK(wait_us(0) == 0);
    int count = 0;
    for (int i = 0; i < 100; i++) /* a second, looking every 10 ms as kshell does */
        count += wait_us(10000) == 'a';
    CHECK(count >= 29 && count <= 30);
    CHECK(wait_us(5000000) == 'a'); /* once, not all of the 5 seconds */
    CHECK(wait_us(0) == 0);

    CHECK(press(B) == 'b'); /* two at once: the last one repeats */
    release(A);
    CHECK(wait_us(500000) == 'b');
    CHECK(press(SHIFT) == 0);
    CHECK(wait_us(40000) == 'b');
    release(SHIFT);
    CHECK(press(A) == 'a');
    release(A);
    CHECK(wait_us(1000000) == 0); /* the one before doesn't come back */
    release(B);
    CHECK(parser.held_count == 0);
}

static void test_keyboards(void)
{
    release(A); /* never pressed: somebody else had the keyboard then */
    CHECK(parser.held_count == 0);

    CHECK(move_on(one, SHIFT, true) == 0);
    CHECK(move_on(two, A, true) == 'A');
    CHECK(move_on(one, A, false) == 0); /* the other one's isn't released */
    CHECK(wait_us(500000) == 'A');
    keyboard_parse_gone(&parser, two);
    CHECK(wait_us(1000000) == 0);
    CHECK(move_on(two, A, true) == 'A');
    keyboard_parse_gone(&parser, one);
    CHECK(move_on(two, B, true) == 'b');
    keyboard_parse_gone(&parser, NULL);
    CHECK(parser.held_count == 0 && wait_us(1000000) == 0);

    for (uint16_t key = A; key < A + KEYBOARD_HELD; key++)
        CHECK(press(key) != 0);
    CHECK(press(Z) == 0);
    release(Z);
    for (uint16_t key = A; key < A + KEYBOARD_HELD; key++)
        release(key);
    CHECK(tap(Z) == 'z');
}

static void use(const char *setting)
{
    keyboard_parse_layout(&parser, layout_find(setting));
}

static void test_other_layouts(void)
{
    use("br");
    CHECK(tap(SEMICOLON) == 0xe7 && tap(ABNT2_SLASH) == '/'); /* the c with a cedilla */
    CHECK(tap(PAD_POINT) == ',');
    press(SHIFT);
    CHECK(tap(SEMICOLON) == 0xc7 && tap(ABNT2_SLASH) == '?');
    release(SHIFT);
    press(RIGHT_ALT); /* third characters */
    CHECK(tap(Q) == '/');
    release(RIGHT_ALT);

    use("us-intl");
    CHECK(tap(QUOTE) == 0 && tap(A) == 0xe1);
    CHECK(tap(A) == 'a');
    CHECK(tap(QUOTE) == 0 && tap(SPACE) == '\'');
    CHECK(tap(QUOTE) == 0 && press(SHIFT) == 0 && tap(E) == 0xc9); /* Shift doesn't end the wait */
    release(SHIFT);
    CHECK(tap(QUOTE) == 0 && tap(LEFT) == KEY_LEFT && tap(A) == 'a'); /* any other key does */
    CHECK(press(QUOTE) == 0 && wait_us(1000000) == 0); /* it doesn't repeat */
    release(QUOTE);
    CHECK(press(A) == 0xe1 && wait_us(500000) == 0xe1); /* and what it makes does */
    release(A);

    CHECK(tap(QUOTE) == 0);
    use("us-intl"); /* no change */
    CHECK(tap(A) == 0xe1 && tap(QUOTE) == 0);
    use("us");
    CHECK(tap(A) == 'a' && tap(QUOTE) == '\'');

    use("fr"); /* the A is where the US layout has the Q */
    CHECK(tap(Q) == 'a' && tap(A) == 'q');
    press(CTRL);
    CHECK(tap(Q) == KEY_CTRL('A') && tap(A) == KEY_CTRL('Q'));
    release(CTRL);
    use("us");
}

static void test_num_lock(void)
{
    CHECK(tap(NUM_LOCK) == 0 && parser.locks == 0);
    check_pad_moves();
    CHECK(tap(84) == '/' && tap(88) == KEY_ENTER);
    CHECK(tap(NUM_LOCK) == 0 && parser.locks == LAYOUT_LOCK_NUM);
    CHECK(tap(PAD_5) == '5' && tap(PAD_7) == '7');
}

void kernel_main(void)
{
    keyboard_parse_start(&parser, layout_find("us"));
    test_layout();
    test_modifiers();
    test_repeat();
    test_keyboards();
    test_other_layouts();
    test_num_lock();
    test_end();
}
