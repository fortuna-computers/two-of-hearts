/* Linked into every library: the mark by which the loader knows it. That of the programs is in the start.c that they
 * are linked with. */
__attribute__((section(".note.TwoOfHearts"), used, aligned(4))) static const struct {
    unsigned name_size, content_size, type;
    char name[12];
} mark = { sizeof mark.name, 0, 2, "TwoOfHearts" };
