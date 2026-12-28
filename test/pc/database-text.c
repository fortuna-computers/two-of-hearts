/* Reads texts and writes them as JSON, for test/pc/database-text.py. The file TEXTS has all of them, each
 * after its size; ANSWERS gets for each the error, the line and the size, then the text. All numbers have
 * 32 bits. */
#include <stdlib.h>

#include "resolver/json.h"
#include "test.h"

static void answer(FILE *answers, const char *text, uint32_t size)
{
    int32_t head[3] = { 0 };
    char *written = NULL;
    size_t written_size = 0;
    Node *root;
    int line;

    head[0] = json_read(text, size, 0, &root, &line);
    head[1] = line;
    if (head[0] == OK)
        head[0] = json_write(root, &written, &written_size);
    head[2] = (int32_t)written_size;
    CHECK(fwrite(head, sizeof head, 1, answers) == 1);
    CHECK(!written || fwrite(written, 1, written_size, answers) == written_size);
    mem_free(written);
    node_free(root);
}

void kernel_main(void)
{
    FILE *texts = fopen(getenv("TEXTS"), "rb"), *answers = fopen(getenv("ANSWERS"), "wb");
    uint32_t size;

    CHECK(texts && answers);
    while (texts && answers && fread(&size, sizeof size, 1, texts) == 1) {
        char *text = malloc(size + 1);

        CHECK(fread(text, 1, size, texts) == size);
        answer(answers, text, size);
        free(text);
    }
    CHECK(answers && fclose(answers) == 0);
    test_end();
}
