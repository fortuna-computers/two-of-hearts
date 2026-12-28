/* Reads texts and writes them again, for test/pc/database-text.py. The file TEXTS has all of them, each
 * after its format (0 for JSON, 1 for TOML) and its size; ANSWERS gets for each the error, the line and
 * the size, then the text. All numbers have 32 bits. */
#include <stdlib.h>

#include "resolver/json.h"
#include "resolver/toml.h"
#include "test.h"

typedef struct {
    Error (*read)(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line);
    Error (*write)(const Node *root, char **text, size_t *size);
} Format;

static const Format formats[] = { { json_read, json_write }, { toml_read, toml_write } };

/* Read and written again, it is the same. */
static bool stays(const Format *format, const char *text, size_t size)
{
    char *again = NULL;
    size_t again_size = 0;
    Node *root;
    int line;
    bool same = format->read(text, size, 0, &root, &line) == OK &&
                format->write(root, &again, &again_size) == OK && again_size == size &&
                memcmp(again, text, size) == 0;

    mem_free(again);
    node_free(root);
    return same;
}

static void answer(FILE *answers, const Format *format, const char *text, uint32_t size)
{
    int32_t head[3] = { 0 };
    char *written = NULL;
    size_t written_size = 0;
    Node *root;
    int line;

    head[0] = format->read(text, size, 0, &root, &line);
    head[1] = line;
    if (head[0] == OK) {
        head[0] = format->write(root, &written, &written_size);
        CHECK(head[0] != OK || stays(format, written, written_size));
    }
    head[2] = (int32_t)written_size;
    CHECK(fwrite(head, sizeof head, 1, answers) == 1);
    CHECK(!written || fwrite(written, 1, written_size, answers) == written_size);
    mem_free(written);
    node_free(root);
}

void kernel_main(void)
{
    FILE *texts = fopen(getenv("TEXTS"), "rb"), *answers = fopen(getenv("ANSWERS"), "wb");
    uint32_t head[2]; /* the format and the size */

    CHECK(texts && answers);
    while (texts && answers && fread(head, sizeof head, 1, texts) == 1) {
        char *text = malloc(head[1] + 1);

        CHECK(fread(text, 1, head[1], texts) == head[1]);
        answer(answers, &formats[head[0]], text, head[1]);
        free(text);
    }
    CHECK(answers && fclose(answers) == 0);
    test_end();
}
