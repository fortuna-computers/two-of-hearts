/* file: what is in each file, by how it begins and never by its name. */
#include <elf.h>
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "common.h"
#include "res2h/res2h.h"
#include "utilities/utf8.h"

const char tool_name[] = "file", tool_usage[] = "file FILE...";

#define LOOKED_AT 4096 /* bytes from the beginning */

typedef struct {
    size_t size;
    unsigned char bytes[LOOKED_AT];
} Start;

/* ---- What always has the same bytes at the same place ---- */

static const struct {
    unsigned short at;
    unsigned char size;
    const char *bytes, *what;
} marks[] = {
    { 0, 4, "2ROM", "an image of /rom" },
    { 0, 17, "Extended Module: ", "an XM module" },
    { 0, 4, "MThd", "a MIDI song" },
    { 1080, 4, "M.K.", "a MOD module" },
    { 1080, 4, "M!K!", "a MOD module" },
    { 0, 8, "\x89PNG\r\n\x1a\n", "a PNG picture" },
    { 0, 4, "GIF8", "a GIF picture" },
    { 0, 3, "\xff\xd8\xff", "a JPEG picture" },
    { 0, 3, "\x1f\x8b\x08", "compressed by gzip" },
    { 257, 5, "ustar", "a tar archive" },
    { 0, 4, "PK\x03\x04", "a zip archive" },
    { 0, 4, "PK\x05\x06", "a zip archive, empty" },
};

static bool has(const Start *start, size_t at, const char *bytes, size_t size)
{
    return start->size >= at + size && memcmp(start->bytes + at, bytes, size) == 0;
}

static const char *find_mark(const Start *start)
{
    for (size_t i = 0; i < sizeof marks / sizeof marks[0]; i++)
        if (has(start, marks[i].at, marks[i].bytes, marks[i].size))
            return marks[i].what;
    return NULL;
}

/* After RIFF there is the size. */
static bool is_wav(const Start *start)
{
    return has(start, 0, "RIFF", 4) && has(start, 8, "WAVE", 4);
}

/* Those of other than four channels: "6CHN". */
static bool is_mod(const Start *start)
{
    return has(start, 1081, "CHN", 3) && start->bytes[1080] >= '1' && start->bytes[1080] <= '9';
}

/* Tags, whose version isn't a letter, or a frame of MPEG layer III, with a bitrate and a frequency that exist. */
static bool is_mp3(const Start *start)
{
    const unsigned char *b = start->bytes;

    if (has(start, 0, "ID3", 3) && start->size > 3 && b[3] < ' ')
        return true;
    return start->size >= 4 && b[0] == 0xff && (b[1] & 0xe6) == 0xe2 && (b[1] & 0x18) != 0x08 && b[2] >> 4 != 0 &&
           b[2] >> 4 != 15 && (b[2] >> 2 & 3) != 3;
}

/* Two letters begin texts too: so also the four bytes that are always 0. */
static bool is_bmp(const Start *start)
{
    return has(start, 0, "BM", 2) && has(start, 6, "\0\0\0\0", 4);
}

/* NULL: a text, or nothing that is known. */
static const char *find_what(const Start *start)
{
    if (start->size == 0)
        return "empty";
    if (is_wav(start))
        return "a WAV sound";
    if (is_mod(start))
        return "a MOD module";
    if (is_mp3(start))
        return "an MP3 sound";
    if (is_bmp(start))
        return "a BMP picture";
    return find_mark(start);
}

/* ---- Programs ---- */

#if defined(__riscv)
#define OWN_MACHINE EM_RISCV
#elif defined(__x86_64__)
#define OWN_MACHINE EM_X86_64
#elif defined(__aarch64__)
#define OWN_MACHINE EM_AARCH64
#else
#error "which processor is this?"
#endif

#define MARK_NAME "TwoOfHearts" /* of the ELF note that all ours have: platform/shared/elf-check.c */
#define NOTES_SIZE 256 /* more than the notes of a file of ours take */

static unsigned find_note(const unsigned char *notes, size_t size)
{
    Elf32_Nhdr note; /* the same in 64 bits */

    for (size_t at = 0; at + sizeof note + sizeof MARK_NAME <= size; at += 4) {
        memcpy(&note, notes + at, sizeof note);
        if (note.n_namesz == sizeof MARK_NAME && memcmp(notes + at + sizeof note, MARK_NAME, sizeof MARK_NAME) == 0)
            return note.n_type;
    }
    return 0;
}

/* Where the notes of the file are, from the entry of this number in its table of segments. False: it isn't of notes, or is
 * beyond what was read. */
static bool notes_position(const Start *start, size_t number, uint64_t *position)
{
    if (start->bytes[EI_CLASS] == ELFCLASS64) {
        Elf64_Ehdr header;
        Elf64_Phdr segment;

        memcpy(&header, start->bytes, sizeof header);
        if (number >= header.e_phnum || header.e_phoff > LOOKED_AT ||
            header.e_phoff + (number + 1) * sizeof segment > start->size)
            return false;
        memcpy(&segment, start->bytes + header.e_phoff + number * sizeof segment, sizeof segment);
        *position = segment.p_offset;
        return segment.p_type == PT_NOTE;
    }

    Elf32_Ehdr header;
    Elf32_Phdr segment;

    memcpy(&header, start->bytes, sizeof header);
    if (number >= header.e_phnum || header.e_phoff > LOOKED_AT ||
        header.e_phoff + (number + 1) * sizeof segment > start->size)
        return false;
    memcpy(&segment, start->bytes + header.e_phoff + number * sizeof segment, sizeof segment);
    *position = segment.p_offset;
    return segment.p_type == PT_NOTE;
}

/* 1: a program of this system, 2: a library, 0: neither. In the files of the Nano the notes come after the code. */
static unsigned find_kind(Block *file, const Start *start)
{
    for (size_t i = 0; i < LOOKED_AT / sizeof(Elf32_Phdr); i++) {
        unsigned char notes[NOTES_SIZE];
        uint64_t position;
        size_t got;

        if (!notes_position(start, i, &position) || res2h_block_read(file, position, notes, sizeof notes, &got) != OK)
            continue;

        unsigned kind = find_note(notes, got);

        if (kind != 0)
            return kind;
    }
    return 0;
}

static void show_elf(Block *file, const Start *start)
{
    static const struct {
        unsigned short machine;
        const char *name;
    } machines[] = {
        { EM_RISCV, "RISC-V" }, { EM_X86_64, "x86-64" },  { EM_AARCH64, "ARM" },
        { EM_386, "x86" },      { EM_ARM, "ARM" },        { EM_XTENSA, "Xtensa" },
    };
    static const char *const types[] = { [ET_REL] = "an object file", [ET_EXEC] = "a program",
                                         [ET_DYN] = "a program or library", [ET_CORE] = "a memory dump" };
    Elf32_Ehdr header; /* up to e_machine it is the same in 64 bits */
    size_t size = offsetof(Elf32_Ehdr, e_version);
    unsigned kind = find_kind(file, start);

    memcpy(&header, start->bytes, size);
    if ((kind == 1 || kind == 2) && header.e_machine == OWN_MACHINE) {
        printf("a %s for this computer\n", kind == 1 ? "program" : "library");
        return;
    }
    if (kind == 1 || kind == 2)
        printf("a %s for ", kind == 1 ? "program" : "library");
    else
        printf("%s of another system, for ", header.e_type < sizeof types / sizeof types[0] && types[header.e_type] ?
                                                 types[header.e_type] : "an ELF file");

    for (size_t i = 0; i < sizeof machines / sizeof machines[0]; i++)
        if (header.e_machine == machines[i].machine) {
            printf("%s, %d bits\n", machines[i].name, header.e_ident[EI_CLASS] == ELFCLASS64 ? 64 : 32);
            return;
        }
    printf("processor %u\n", header.e_machine);
}

/* ---- Texts ---- */

/* "ASCII text", "UTF-8 text", or NULL. */
static const char *find_text(const Start *start)
{
    const char *text = (const char *)start->bytes;
    bool ascii = true;

    for (size_t at = 0; at < start->size;) {
        uint32_t character;
        size_t left = start->size - at, size = utf8_decode(text + at, left, &character);

        if (character == UTF8_INVALID) /* unless it goes on after what was read */
            return start->size == LOOKED_AT && left < 4 && utf8_size(start->bytes[at]) > left ? "UTF-8 text" : NULL;
        if (character == 0 || character == 0x7f || (character < ' ' && !strchr("\a\b\t\n\v\f\r\x1b", (int)character)))
            return NULL;
        if (character > 0x7f)
            ascii = false;
        at += size;
    }
    return ascii ? "ASCII text" : "UTF-8 text";
}

/* After "#!", to the end of the line. */
static void show_script(const Start *start)
{
    const char *line = (const char *)start->bytes + 2, *end = (const char *)start->bytes + start->size;

    while (line < end && *line == ' ')
        line++;

    const char *at = line;

    while (at < end && *at != '\n' && *at != '\r')
        at++;
    printf("a script for %.*s\n", (int)(at - line), line);
}

/* ---- Each thing ---- */

static Error show_open(Block *file)
{
    static Start start;
    Error e = res2h_block_read(file, 0, start.bytes, sizeof start.bytes, &start.size);

    if (e != OK)
        return e;
    if (has(&start, 0, ELFMAG, SELFMAG) && start.size >= sizeof(Elf64_Ehdr)) {
        show_elf(file, &start);
        return OK;
    }

    const char *what = find_what(&start), *text = what ? NULL : find_text(&start);

    if (text && has(&start, 0, "#!", 2))
        show_script(&start);
    else
        printf("%s\n", what ? what : text ? text : "data");
    return OK;
}

static Error show_content(const char *path)
{
    Block *file;
    Error e = res2h_block_open(path, OPEN_READ, &file);

    if (e != OK)
        return e;
    e = show_open(file);
    res2h_block_close(file);
    return e;
}

/* In / and /dev all say that they are folders: only opening one tells. A stream isn't opened, which could take it from
 * somebody. */
static B2hFileType look_closer(const char *path)
{
    B2hFolder *folder;
    Database *db;
    Block *block;
    Error e = b2h_folder_open(path, &folder);

    if (e == OK)
        b2h_folder_close(folder);
    if (e != ERROR_FILE_NOT_FOLDER && e != ERROR_WRONG_TYPE)
        return B2H_FOLDER;
    if (res2h_db_open(path, OPEN_READ, &db, NULL, 0) == OK) {
        res2h_db_close(db);
        return B2H_DATABASE;
    }
    if (res2h_block_open(path, OPEN_READ, &block) == OK) {
        res2h_block_close(block);
        return B2H_BLOCK;
    }
    return B2H_STREAM;
}

static int show(const char *word)
{
    static B2hFileInfo info;
    char path[PATH_SIZE], target[PATH_SIZE];

    if (!full_path(word, path))
        return RESULT_FAILED;

    Error e = b2h_file_info(path, &info);

    if (e == OK && info.type == B2H_LINK)
        e = b2h_link_target(path, target, sizeof target);
    if (e != OK)
        return fail(word, e);
    if (info.type == B2H_FOLDER)
        info.type = look_closer(path);

    printf("%s: ", word);
    switch (info.type) {
    case B2H_FILE:
        e = show_content(path);
        if (e != OK) {
            printf("can't be read\n");
            return fail(word, e);
        }
        break;
    case B2H_FOLDER: printf("a folder\n"); break;
    case B2H_LINK: printf("a link to %s\n", target); break;
    case B2H_STREAM: printf("a stream\n"); break;
    case B2H_BLOCK: printf("a block\n"); break;
    case B2H_DATABASE: printf("a database\n"); break;
    case B2H_GIVEN: printf("something open, given by a program\n"); break;
    }
    return 0;
}

int main(int count, char **args)
{
    int result = 0, first = first_argument(count, args);

    if (first == 0 || first >= count)
        return show_usage();
    for (int i = first; i < count; i++)
        if (show(args[i]) != 0)
            result = RESULT_FAILED;
    return finish(result);
}
