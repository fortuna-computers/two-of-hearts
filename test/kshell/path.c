/* From words to paths, and the prompt. What Tab offers is in test/pc/kshell-folders.c. */
#include "internal.h"
#include "kernel.h"
#include "test.h"

/* Allocated: on the Nano the variables of all the tests share the little internal memory. */
static char *path, *folder, *word; /* of PATH_BYTES + 1 */

static void check_path(int line, const char *from, const char *typed, const char *wanted)
{
    path_set_folder(from);
    test_check(path_of(typed, path) && strcmp(path, wanted) == 0, __FILE__, line, typed);
    test_check(strcmp(path_folder(), from) == 0, __FILE__, line, "the folder stays");
}
#define PATH(from, typed, wanted) check_path(__LINE__, from, typed, wanted)

static void test_joining(void)
{
    CHECK(strcmp(path_folder(), "/") == 0);
    PATH("/", "", "/");
    PATH("/", "/", "/");
    PATH("/", "a", "/a");
    PATH("/", "a/b/", "/a/b");
    PATH("/a/b", "", "/a/b");
    PATH("/a/b", ".", "/a/b");
    PATH("/a/b", "c", "/a/b/c");
    PATH("/a/b", "/c", "/c");
    PATH("/a/b", "..", "/a");
    PATH("/a/b", "../c", "/a/c");
    PATH("/a/b", "../..", "/");
    PATH("/a/b", "../../../../c", "/c");
    PATH("/", "..", "/");
    PATH("/a", "//b///c//", "/b/c");
    PATH("/a", "b/./c/../d", "/a/b/d");
    PATH("/a", "...", "/a/...");
    PATH("/a", "..b/.c", "/a/..b/.c");
    PATH("/a", "two words", "/a/two words");
}

/* A path of this many bytes, made of names of 9. */
static void make_long(char *to, size_t size)
{
    for (size_t i = 0; i < size; i++)
        to[i] = i % 10 ? 'x' : '/';
    to[size] = '\0';
}

static void test_longest(void)
{
    path_set_folder("/a");
    make_long(word, PATH_BYTES - 1); /* 1,023, which ends in a name */
    CHECK(path_of(word, path) && strcmp(path, word) == 0);
    make_long(word, PATH_BYTES);
    output_clear();
    CHECK(!path_of(word, path));
    CHECK(output_text().size > 0);

    make_long(folder, PATH_BYTES - 3);
    path_set_folder(folder);
    CHECK(path_of("b", path) && strlen(path) == PATH_BYTES - 1);
    CHECK(!path_of("bc", path));
    CHECK(path_of("../bc", path)); /* only the clean path counts */
}

static void check_prompt(int line, const char *from, unsigned columns, const char *wanted)
{
    path_set_folder(from);
    test_check(strcmp(path_prompt(columns), wanted) == 0, __FILE__, line, path_prompt(columns));
}
#define PROMPT(from, columns, wanted) check_prompt(__LINE__, from, columns, wanted)

static void test_prompt(void)
{
    PROMPT("/", 80, "kshell> ");
    PROMPT("/sd/music", 80, "kshell /sd/music> ");
    PROMPT("/123456789", 30, "kshell /123456789> ");
    PROMPT("/1234567890", 30, "kshell ...4567890> ");
    PROMPT("/1234567890", 20, "kshell ...890> ");
    PROMPT("/caf\303\251s", 20, "kshell /caf\303\251s> "); /* characters, not bytes */
    PROMPT("/12\303\251\303\251\303\251", 15, "kshell ...\303\251\303\251> ");
    PROMPT("/a\nb", 80, "kshell /a?b> ");
    make_long(folder, PATH_BYTES - 1);
    path_set_folder(folder);
    CHECK(strlen(path_prompt(1000)) == strlen("kshell > ") + 60);
    path_set_folder("/");
}

void kernel_main(void)
{
    path = mem_alloc(3 * (PATH_BYTES + 1));
    CHECK(path != NULL);
    folder = path + PATH_BYTES + 1;
    word = folder + PATH_BYTES + 1;
    test_joining();
    test_longest();
    test_prompt();
    mem_free(path);
    test_end();
}
