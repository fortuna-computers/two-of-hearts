/* Writes a table of iconv, as it is in memory, from musl's header with its numbers: all our processors are
 * little-endian.
 *
 * Usage: make-iconv-tables NAME > FILE
 *
 * The Makefile calls it for each file of /rom/lib/iconv. library/c/iconv-tables.c reads them. */
#include <stdio.h>
#include <string.h>

#include "../library/c/iconv-tables.h"

static const unsigned short jis0208[] = {
#include "../third_party/musl/src/locale/jis0208.h"
};
static const unsigned short revjis[] = {
#include "../third_party/musl/src/locale/revjis.h"
};
static const unsigned short gb18030[] = {
#include "../third_party/musl/src/locale/gb18030.h"
};
static const unsigned short big5[] = {
#include "../third_party/musl/src/locale/big5.h"
};
static const unsigned short hkscs[] = {
#include "../third_party/musl/src/locale/hkscs.h"
};
static const unsigned short ksc[] = {
#include "../third_party/musl/src/locale/ksc.h"
};

int main(int count, char **args)
{
    static const struct {
        const char *name;
        unsigned count;
    } expected[TABLE_COUNT] = ICONV_TABLES;
    static const struct {
        const unsigned short *numbers;
        size_t size;
    } tables[TABLE_COUNT] = {
        [TABLE_JIS0208] = { jis0208, sizeof jis0208 }, [TABLE_REVJIS] = { revjis, sizeof revjis },
        [TABLE_GB18030] = { gb18030, sizeof gb18030 }, [TABLE_BIG5] = { big5, sizeof big5 },
        [TABLE_HKSCS] = { hkscs, sizeof hkscs },       [TABLE_KSC] = { ksc, sizeof ksc },
    };

    for (int i = 0; count == 2 && i < TABLE_COUNT; i++) {
        if (strcmp(args[1], expected[i].name) != 0)
            continue;
        if (tables[i].size != expected[i].count * sizeof(unsigned short)) {
            fprintf(stderr, "make-iconv-tables: %s has %zu bytes, and not what iconv-tables.h says\n", args[1],
                    tables[i].size);
            return 1;
        }
        return fwrite(tables[i].numbers, tables[i].size, 1, stdout) == 1 && fflush(stdout) == 0 ? 0 : 1;
    }
    fprintf(stderr, "make-iconv-tables: which table?\n");
    return 2;
}
