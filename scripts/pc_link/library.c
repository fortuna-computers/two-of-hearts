/* What Python needs from the C side, besides the functions of connection.h and the table of signatures.c: a
 * Connection, and tables with the layout of the structs and the numbers of the headers, so that structs.py is
 * checked against them and repeats no number. The Makefile makes build/pc/libpc-link.so of it.
 * Full description: doc/internals/pc-tool.md */
#include <stdlib.h>

#include "block.h" /* AT_END */
#include "calls.h"
#include "introspection.h"
#include "pc-link/connection.h"
#include "pc-link/requests.h"
#include "pc-link/signatures.h"
#include "platform.h" /* FOREVER */
#include "resolver/db-value.h"
#include "stream.h" /* WAIT_READ */
#include "text-grid.h"

Connection *library_connection_new(ConnectionSide side,
                                   void (*text)(void *context, const char *text, size_t size))
{
    Connection *c = malloc(sizeof *c);

    if (c)
        connection_init(c, side, text, NULL);
    return c;
}

void library_connection_free(Connection *c)
{
    free(c);
}

/* The picture of the text mode: width * height numbers of text_colors. False: that size doesn't have so many cells. */
bool library_text_picture(const TextCell *cells, unsigned columns, unsigned rows, unsigned width, unsigned height,
                          unsigned cursor_column, unsigned cursor_row, bool cursor_visible, uint8_t *to)
{
    /* A smaller screen has no cells, and TEXT_CELLS would wrap around. */
    if (width < 3 * FONT_WIDTH || height < 3 * FONT_HEIGHT || columns != width / FONT_WIDTH - 2 ||
        rows != height / FONT_HEIGHT - 2)
        return false;

    TextCell *own = malloc(TEXT_CELLS(width, height) * sizeof *own);
    if (!own)
        return false;

    TextGrid grid;
    Error e = OK;

    text_grid_open(&grid, own, width, height);
    for (unsigned row = 0; e == OK && row < rows; row++)
        e = text_grid_write(&grid, 0, row, cells + (size_t)row * columns, columns);
    if (e == OK)
        e = text_grid_place_cursor(&grid, cursor_column, cursor_row, cursor_visible);
    for (unsigned y = 0; e == OK && y < height; y++)
        text_grid_line(&grid, y, true, to + (size_t)y * width);
    free(own);
    return e == OK;
}

/* Such as "ERROR_NOT_FOUND", or NULL. The compiler complains here if one is missing. */
const char *library_error_name(Error e)
{
#define NAME(error) case error: return #error
    switch (e) {
    NAME(OK);
    NAME(ERROR_BAD_REQUEST);
    NAME(ERROR_NOT_SUPPORTED);
    NAME(ERROR_NO_MEMORY);
    NAME(ERROR_GONE);
    NAME(ERROR_NO_ANSWER);
    NAME(ERROR_DISK_DAMAGED);
    NAME(ERROR_NETWORK_TRY_LATER);
    NAME(ERROR_NETWORK_PORT_IN_USE);
    NAME(ERROR_NETWORK_REFUSED);
    NAME(ERROR_NETWORK_NOT_FOUND);
    NAME(ERROR_NETWORK_UNREACHABLE);
    NAME(ERROR_NETWORK_CONNECTION_LOST);
    NAME(ERROR_WIFI_WRONG_PASSWORD);
    NAME(ERROR_WIFI_NOT_IN_RANGE);
    NAME(ERROR_BLUETOOTH_NOT_PAIRED);
    NAME(ERROR_NVRAM_NO_VALUE);
    NAME(ERROR_NVRAM_FULL);
    NAME(ERROR_I2C_NOBODY);
    NAME(ERROR_FILE_NOT_FOUND);
    NAME(ERROR_FILE_EXISTS);
    NAME(ERROR_FILE_IS_LINK);
    NAME(ERROR_FILE_IS_FOLDER);
    NAME(ERROR_FILE_NOT_FOLDER);
    NAME(ERROR_FILE_NOT_EMPTY);
    NAME(ERROR_FILE_BAD_NAME);
    NAME(ERROR_FILE_READ_ONLY);
    NAME(ERROR_FILE_OPEN);
    NAME(ERROR_FILE_NO_SPACE);
    NAME(ERROR_FILE_TOO_BIG);
    NAME(ERROR_FILE_DAMAGED);
    NAME(ERROR_NOT_FOUND);
    NAME(ERROR_OTHER_VERSION);
    NAME(ERROR_TEST_FAILED);
    NAME(ERROR_BLUETOOTH_NO_NUMBER);
    NAME(ERROR_FILE_TOO_MANY_LINKS);
    NAME(ERROR_WRONG_TYPE);
    NAME(ERROR_KEYS_END);
    NAME(ERROR_BAD_TEXT);
    NAME(ERROR_NOTHING_NOW);
    NAME(ERROR_TIME_LIMIT);
    NAME(ERROR_STREAM_END);
    NAME(ERROR_STREAM_LOST);
    NAME(ERROR_STREAM_MESSAGE_TOO_LONG);
    NAME(ERROR_STOPPED);
    NAME(ERROR_STREAM_NO_READER);
    NAME(ERROR_BLOCK_MAPPED);
    NAME(ERROR_PROCESS_TOO_MANY_ARGS);
    NAME(ERROR_FILE_BEING_WRITTEN);
    NAME(ERROR_NOT_A_PROGRAM);
    NAME(ERROR_OTHER_PLATFORM);
    NAME(ERROR_CANCELLED);
    NAME(ERROR_TOO_MANY_OPEN);
    NAME(ERROR_SOUND_FORMAT);
    NAME(ERROR_SETTINGS_NO_CARD);
    NAME(ERROR_NETWORK_NONE);
    NAME(ERROR_IN_USE);
    NAME(ERROR_INTERRUPTED);
    NAME(ERROR_NO_LIBRARY);
    }
#undef NAME
    return NULL;
}

/* Both tables end with a row of zeros. */

typedef struct {
    const char *name;
    int64_t value; /* as a number goes over the link: AT_END is -1 */
} LibraryNumber;

#define NUMBER(name) { #name, (int64_t)(name) }

const LibraryNumber library_numbers[] = {
    NUMBER(INTROSPECTION_VERSION),
    NUMBER(INTROSPECTION_PART),
    NUMBER(INTROSPECTION_VALUE),
    NUMBER(INTROSPECTION_ITEM),
    NUMBER(INTROSPECTION_ACTION),
    NUMBER(INTROSPECTION_CHANGE),
    NUMBER(INTROSPECTION_RUN),
    NUMBER(INTROSPECTION_BOOL),
    NUMBER(INTROSPECTION_NUMBER),
    NUMBER(INTROSPECTION_TEXT),
    NUMBER(INTROSPECTION_CHOICE),
    NUMBER(INTROSPECTION_ERROR),
    NUMBER(INTROSPECTION_TIME),
    NUMBER(INTROSPECTION_LIST),
    NUMBER(CALL_INTROSPECT),
    NUMBER(REQUESTS_MAX),
    NUMBER(CONNECTION_VERSION),
    NUMBER(CONNECTION_PC),
    NUMBER(CONNECTION_BOARD),
    NUMBER(CONNECTION_CLOSED),
    NUMBER(CONNECTION_OPENING),
    NUMBER(CONNECTION_OPEN),
    NUMBER(CONNECTION_PAUSED),
    NUMBER(CONNECTION_NEVER_OPENED),
    NUMBER(CONNECTION_SAID_GOODBYE),
    NUMBER(CONNECTION_SILENT),
    NUMBER(CONNECTION_OTHER_VERSION),
    NUMBER(PACKET_DATA_MAX),
    NUMBER(PC_DATA_MAX),
    NUMBER(PC_TEXT_MAX),
    NUMBER(FOREVER),
    NUMBER(AT_END),
    NUMBER(OPEN_READ),
    NUMBER(OPEN_WRITE),
    NUMBER(OPEN_CREATE),
    NUMBER(OPEN_NEW),
    NUMBER(OPEN_EMPTY),
    NUMBER(OPEN_END),
    NUMBER(FROM_START),
    NUMBER(FROM_HERE),
    NUMBER(FROM_END),
    NUMBER(WAIT_READ),
    NUMBER(WAIT_WRITE),
    NUMBER(DB_NULL),
    NUMBER(DB_BOOL),
    NUMBER(DB_INT),
    NUMBER(DB_DECIMAL),
    NUMBER(DB_TEXT),
    NUMBER(DB_LIST),
    NUMBER(DB_OBJECT),
    { 0 },
};

typedef struct {
    const char *in, *field; /* field: NULL for the whole struct */
    uint32_t offset, size;
} LibraryField;

#define WHOLE(type) { #type, NULL, 0, sizeof(type) }
#define FIELD(type, field) { #type, #field, offsetof(type, field), sizeof(((type *)0)->field) }
/* The fields of an item are a struct without a name. */
#define ITEM_FIELD(field)                                                         \
    { "IntrospectionItemField", #field,                                           \
      offsetof(IntrospectionItem, fields[0].field) - offsetof(IntrospectionItem, fields), \
      sizeof(((IntrospectionItem *)0)->fields[0].field) }

const LibraryField library_fields[] = {
    WHOLE(IntrospectionRequest),
    FIELD(IntrospectionRequest, part),
    FIELD(IntrospectionRequest, name),
    FIELD(IntrospectionRequest, number),
    FIELD(IntrospectionRequest, item),
    FIELD(IntrospectionRequest, texts_count),
    FIELD(IntrospectionRequest, texts),

    WHOLE(IntrospectionField),
    FIELD(IntrospectionField, min),
    FIELD(IntrospectionField, max),
    FIELD(IntrospectionField, name),
    FIELD(IntrospectionField, help),
    FIELD(IntrospectionField, wanted),
    FIELD(IntrospectionField, type),
    FIELD(IntrospectionField, reserved),

    WHOLE(IntrospectionPart),
    FIELD(IntrospectionPart, name),
    FIELD(IntrospectionPart, cause),
    FIELD(IntrospectionPart, state),
    FIELD(IntrospectionPart, error),
    FIELD(IntrospectionPart, last_error),
    FIELD(IntrospectionPart, last_error_time),
    FIELD(IntrospectionPart, is_driver),
    FIELD(IntrospectionPart, failed),
    FIELD(IntrospectionPart, errors),
    FIELD(IntrospectionPart, restarts),

    WHOLE(IntrospectionValue),
    FIELD(IntrospectionValue, field),
    FIELD(IntrospectionValue, text),
    FIELD(IntrospectionValue, normal_limits),
    FIELD(IntrospectionValue, can_change),
    FIELD(IntrospectionValue, normal),

    { "IntrospectionItemField", NULL, 0, sizeof(((IntrospectionItem *)0)->fields[0]) },
    ITEM_FIELD(name),
    ITEM_FIELD(text),
    WHOLE(IntrospectionItem),
    FIELD(IntrospectionItem, count),
    FIELD(IntrospectionItem, more),
    FIELD(IntrospectionItem, fields),

    WHOLE(IntrospectionAction),
    FIELD(IntrospectionAction, name),
    FIELD(IntrospectionAction, help),
    FIELD(IntrospectionAction, arguments_count),
    FIELD(IntrospectionAction, reserved),
    FIELD(IntrospectionAction, arguments),

    WHOLE(IntrospectionText),
    FIELD(IntrospectionText, text),

    WHOLE(RequestStart),
    FIELD(RequestStart, number),
    FIELD(RequestStart, call),

    WHOLE(IntrospectStart),
    FIELD(IntrospectStart, version),
    FIELD(IntrospectStart, operation),

    WHOLE(AnswerStart),
    FIELD(AnswerStart, number),
    FIELD(AnswerStart, error),

    WHOLE(Signature),
    FIELD(Signature, call),
    FIELD(Signature, name),
    FIELD(Signature, arguments),
    FIELD(Signature, results),

    /* Python knows only its first fields. */
    FIELD(Connection, state),
    FIELD(Connection, end),
    FIELD(Connection, other_version),
    FIELD(Connection, id),
    FIELD(Connection, resent),
    FIELD(Connection, missed),
    { 0 },
};
