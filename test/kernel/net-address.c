/* Addresses as text, there and back. */
#include "net/address.h"
#include "test.h"

/* The text that it gives back, or "bad". A name is given back whole. */
static const char *there_and_back(const char *text)
{
    static char back[HOST_SIZE + 8];
    Destination to;

    if (!destination_from_text(text, &to))
        return "bad";
    if (to.host[0])
        snprintf(back, sizeof back, "%s:%u", to.host, to.address.port);
    else
        address_to_text(&to.address, back);
    return back;
}

static void check(int line, const char *text, const char *expected)
{
    const char *found = there_and_back(text);

    if (strcmp(found, expected) != 0) {
        char message[220];

        snprintf(message, sizeof message, "\"%.60s\": expected %.60s, found %.60s\n", text, expected, found);
        test_print(message);
        test_check(false, __FILE__, line, "there and back");
    }
}

#define SAME(text) check(__LINE__, text, text)
#define GIVES(text, expected) check(__LINE__, text, expected)
#define BAD(text) check(__LINE__, text, "bad")

static void test_good(void)
{
    SAME("10.0.0.5:80");
    SAME("0.0.0.0:1");
    SAME("255.255.255.255:65535");
    SAME("example.com:80");
    SAME("a:1");
    SAME("My_host-2.EXAMPLE.com:443");
    GIVES("localhost:80", "127.0.0.1:80");
    GIVES("LocalHost:80", "127.0.0.1:80");
    SAME("localhost.com:80");
    SAME("localhos:80");

    /* These only look like addresses. */
    SAME("10.0.0.256:80");
    SAME("10.0.0:80");
    SAME("10.0.0.5.6:80");
    SAME("010.0.0.5:80");
    SAME("10.0.0.5a:80");

    SAME("[::1]:80");
    SAME("[::]:80");
    SAME("[1:2:3:4:5:6:7:8]:80");
    SAME("[fe80::1:2]:65535");
    SAME("[1::]:80");
    SAME("[1:0:2::3]:80");
    SAME("[1:2:3:4:5:6:7:0]:80"); /* one zero isn't worth a "::" */
    SAME("[ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff]:65535");
    GIVES("[0:0:0:0:0:0:0:1]:80", "[::1]:80");
    GIVES("[2001:0DB8::00ab]:80", "[2001:db8::ab]:80");
    GIVES("[1:0:0:2:3:0:0:4]:80", "[1::2:3:0:0:4]:80"); /* the first of two */
    GIVES("[1:0:0:2:0:0:0:4]:80", "[1:0:0:2::4]:80");   /* the longest */
    GIVES("[1::2:3:4:5:6:7]:80", "[1:0:2:3:4:5:6:7]:80");
}

static void test_bad(void)
{
    static char name[300];

    BAD("");
    BAD(":80");
    BAD("example.com");
    BAD("example.com:");
    BAD("example.com:0");
    BAD("example.com:65536");
    BAD("example.com:99999999999999999999");
    BAD("example.com:080");
    BAD("example.com:+80");
    BAD("example.com: 80");
    BAD("example.com:80 ");
    BAD("example.com:80:80");
    BAD("exam ple.com:80");
    BAD("exa/mple.com:80");
    BAD("ex\xc3\xa1mple.com:80");
    BAD("::1:80");
    BAD("[::1]");
    BAD("[::1]80");
    BAD("[::1]:");
    BAD("[::1:80");
    BAD("[");
    BAD("[]:80");
    BAD("[:]:80");
    BAD("[:1]:80");
    BAD("[1:]:80");
    BAD("[:::]:80");
    BAD("[1:2:3:4:5:6:7]:80");
    BAD("[1:2:3:4:5:6:7:8:9]:80");
    BAD("[1:2:3:4::5:6:7:8]:80");
    BAD("[1::2::3]:80");
    BAD("[12345::]:80");
    BAD("[g::]:80");
    BAD("[1::2 ]:80");
    BAD("[fe80::1%eth0]:80");
    BAD("[10.0.0.5]:80");

    memset(name, 'a', 253);
    strcpy(name + 253, ":80");
    SAME(name);
    memset(name, 'a', 254);
    strcpy(name + 254, ":80");
    BAD(name);
}

/* This side's: numbers and localhost, with any port, 0 too. */
static void test_own(void)
{
    static const struct {
        const char *text, *expected;
        uint16_t port;
    } right[] = {
        { "127.0.0.1:8080", "127.0.0.1:8080", 8080 }, { "0.0.0.0:5000", "0.0.0.0:5000", 5000 },
        { "10.0.0.7:0", "10.0.0.7", 0 },              { "10.0.0.7:65535", "10.0.0.7:65535", 65535 },
        { "localhost:0", "127.0.0.1", 0 },            { "LocalHost:80", "127.0.0.1:80", 80 },
        { "[::1]:0", "::1", 0 },
    };
    static const char *const wrong[] = {
        "", ":", ":80", "10.0.0.7", "10.0.0.7:", "10.0.0.7:65536", "10.0.0.7:00", "10.0.0.7:-1", "10.0.0.7:80 ",
        "10.0.0.256:80", "example.com:80", "localhost", "[::1]", "::1:80",
    };
    char text[ADDRESS_SIZE];
    NetworkAddress own;

    for (size_t i = 0; i < sizeof right / sizeof right[0]; i++) {
        CHECK(own_address_from_text(right[i].text, &own) && own.port == right[i].port);
        address_to_text(&own, text);
        CHECK(strcmp(text, right[i].expected) == 0);
    }
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(!own_address_from_text(wrong[i], &own));
}

static const char *host_back(const char *text)
{
    static char back[ADDRESS_SIZE];
    Destination to;

    if (!host_from_text(text, &to) || to.address.port)
        return "bad";
    if (to.host[0])
        return strcmp(to.host, text) == 0 ? "name" : "bad";
    address_to_text(&to.address, back);
    return back;
}

static void test_hosts(void)
{
    static const struct {
        const char *text, *expected;
    } hosts[] = {
        { "example.com", "name" },    { "10.0.0.256", "name" },  { "10.0.0.5", "10.0.0.5" },
        { "LOCALHOST", "127.0.0.1" }, { "::1", "::1" },          { "FD00:0::1", "fd00::1" },
        { "1::", "1::" },             { "", "bad" },             { "example.com:80", "bad" },
        { "10.0.0.5:80", "bad" },     { "[::1]", "bad" },        { "::1]", "bad" },
        { "[::1]:80", "bad" },        { ":", "bad" },            { "1:2", "bad" },
        { "exam ple", "bad" },        { "1:2:3:4:5:6:7:", "bad" },
    };

    for (size_t i = 0; i < sizeof hosts / sizeof hosts[0]; i++)
        CHECK(strcmp(host_back(hosts[i].text), hosts[i].expected) == 0);
    CHECK(host_is_name("a-b_c.d1") && !host_is_name("") && !host_is_name("a b"));
    CHECK(host_is_localhost("LocalHost") && !host_is_localhost("localhost.com"));
}

static void test_text(void)
{
    char text[ADDRESS_SIZE];

    address_to_text(&(NetworkAddress){ .bytes = { 10, 0, 0, 5 } }, text);
    CHECK(strcmp(text, "10.0.0.5") == 0);
    address_to_text(&(NetworkAddress){ .v6 = true, .bytes = { [15] = 1 } }, text);
    CHECK(strcmp(text, "::1") == 0);
}

static void test_this_computer(void)
{
    static const struct {
        const char *text;
        bool is;
    } addresses[] = { { "127.0.0.1:1", true }, { "127.9.9.9:1", true }, { "[::1]:1", true },
                      { "10.0.0.1:1", false }, { "[::2]:1", false }, { "[7f00::1]:1", false } };
    Destination to;

    for (size_t i = 0; i < sizeof addresses / sizeof addresses[0]; i++) {
        CHECK(destination_from_text(addresses[i].text, &to));
        CHECK(address_is_this_computer(&to.address) == addresses[i].is);
    }
}

void kernel_main(void)
{
    test_good();
    test_bad();
    test_own();
    test_hosts();
    test_text();
    test_this_computer();
    test_end();
}
