/* The tables of iconv for Chinese, Japanese and Korean, each in a file, of numbers of 16 bits:
 * doc/internals/c-library.md "Character sets". scripts/make-iconv-tables.c makes the files when the system is built. */
#ifndef ICONV_TABLES_H
#define ICONV_TABLES_H

#define JIS0208_ROWS 84
#define JIS0208_COLUMNS 94
#define GB18030_ROWS 126
#define GB18030_COLUMNS 190
#define BIG5_ROWS 89
#define BIG5_COLUMNS 157
#define HKSCS_COUNT 5172
#define KSC_ROWS 93
#define KSC_COLUMNS 94
#define REVJIS_COUNT 6879

typedef enum {
    TABLE_JIS0208,
    TABLE_REVJIS, /* places in jis0208, by what they have there */
    TABLE_GB18030,
    TABLE_BIG5,
    TABLE_HKSCS, /* what Hong Kong adds to Big5 */
    TABLE_KSC,
    TABLE_COUNT
} IconvTable;

/* The name of the file, and how many numbers it has. */
#define ICONV_TABLES                                                \
    {                                                               \
        [TABLE_JIS0208] = { "jis0208", JIS0208_ROWS * JIS0208_COLUMNS }, \
        [TABLE_REVJIS] = { "revjis", REVJIS_COUNT },                \
        [TABLE_GB18030] = { "gb18030", GB18030_ROWS * GB18030_COLUMNS }, \
        [TABLE_BIG5] = { "big5", BIG5_ROWS * BIG5_COLUMNS },        \
        [TABLE_HKSCS] = { "hkscs", HKSCS_COUNT },                   \
        [TABLE_KSC] = { "ksc", KSC_ROWS * KSC_COLUMNS },            \
    }

/* Loads it, the first time. NULL, with errno: EINVAL if its file isn't there, or ENOMEM. */
__attribute__((visibility("hidden"))) const unsigned short *iconv_table(IconvTable which);

#endif
