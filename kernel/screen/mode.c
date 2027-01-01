#include "screen/mode.h"

#include <stdio.h>
#include <string.h>

#include "screen/first-mode.h"

#define COLORS 256
#define MOST_MODES 16

/* The last answer of the driver, only those with 256 colors. With screen_lock. */
static GraphicsMode modes[MOST_MODES];
static unsigned mode_count;

Error mode_ask(Device *d)
{
    unsigned count = 0;
    Error e = graphics_modes(d, modes, MOST_MODES, &count);

    if (e != OK)
        return e;
    mode_count = 0;
    for (unsigned i = 0; i < count && i < MOST_MODES; i++)
        if (modes[i].colors == COLORS)
            modes[mode_count++] = modes[i];
    return OK;
}

Error mode_set(Device *d, int64_t width, int64_t height, unsigned pictures)
{
    const GraphicsMode *wanted = NULL;
    Framebuffer unused;
    Error e = mode_ask(d);

    if (e != OK)
        return e;
    for (unsigned i = 0; i < mode_count && !wanted; i++)
        if (modes[i].width == width && modes[i].height == height)
            wanted = &modes[i];
    if (!wanted)
        return ERROR_BAD_REQUEST;
    if (wanted->monitor == MONITOR_REFUSES || (pictures == 2 && !wanted->two_pictures))
        return ERROR_NOT_SUPPORTED;
    if (!pictures)
        pictures = wanted->two_pictures ? screen_state.pictures : 1;
    e = graphics_set_mode(d, wanted->width, wanted->height, COLORS, pictures, &unused);
    if (e == OK)
        screen_keep_mode(wanted->width, wanted->height, pictures);
    return e;
}

/* ---- The list in the settings ---- */

typedef enum { MODE_WIDTH, MODE_HEIGHT, MODE_MONITOR, FIELDS } Field;
static const char *const fields[FIELDS] = { "width", "height", "monitor" };
static const char *const answers[] = {
    [MONITOR_UNKNOWN] = "unknown", [MONITOR_ACCEPTS] = "accepts", [MONITOR_REFUSES] = "refuses",
};

/* What a key such as "modes/3/width" is about. */
typedef struct {
    enum { NOTHING, ALL, ONE, FIELD } what;
    GraphicsMode mode; /* of ONE and FIELD */
    Field field;
} Found;

static unsigned count_modes(void)
{
    lock(&screen_lock);
    unsigned count = mode_count;
    unlock(&screen_lock);
    return count;
}

static Found find(const char *key)
{
    Found found = { .what = NOTHING };
    char item[24];

    if (strcmp(key, MODES_KEY) == 0) {
        found.what = ALL;
        return found;
    }
    lock(&screen_lock);
    for (unsigned i = 0; i < mode_count && found.what == NOTHING; i++) {
        size_t length = (size_t)snprintf(item, sizeof item, MODES_KEY "/%u", i);

        if (strncmp(key, item, length) != 0 || (key[length] && key[length] != '/'))
            continue;
        found.mode = modes[i];
        if (!key[length])
            found.what = ONE;
        for (int f = 0; f < FIELDS && found.what == NOTHING; f++)
            if (key[length] && strcmp(key + length + 1, fields[f]) == 0) {
                found.what = FIELD;
                found.field = (Field)f;
            }
        break;
    }
    unlock(&screen_lock);
    return found;
}

bool mode_has_key(const char *key)
{
    const size_t length = strlen(MODES_KEY);

    return strncmp(key, MODES_KEY, length) == 0 && (!key[length] || key[length] == '/');
}

static Error list_modes(Names *names)
{
    char position[12];
    Error e = OK;

    screen_ask_modes();
    for (unsigned i = 0, count = count_modes(); i < count && e == OK; i++) {
        snprintf(position, sizeof position, "%u", i);
        e = names_add(names, position, NULL);
    }
    return e;
}

Error mode_list_keys(const char *inside, Names *names)
{
    Error e = OK;

    switch (find(inside).what) {
    case ALL:
        return list_modes(names);
    case ONE:
        for (int f = 0; f < FIELDS && e == OK; f++)
            e = names_add(names, fields[f], NULL);
        return e;
    case FIELD:
        return ERROR_WRONG_TYPE;
    case NOTHING:
        break;
    }
    return ERROR_NOT_FOUND;
}

Error mode_get(const char *key, DbValue *value)
{
    const Found found = find(key);

    switch (found.what) {
    case ALL:
        value->type = DB_LIST;
        return OK;
    case ONE:
        value->type = DB_OBJECT;
        return OK;
    case FIELD:
        if (found.field == MODE_MONITOR) {
            value->type = DB_TEXT;
            return db_value_set_text(value, answers[found.mode.monitor]);
        }
        value->type = DB_INT;
        value->integer = found.field == MODE_WIDTH ? found.mode.width : found.mode.height;
        return OK;
    case NOTHING:
        break;
    }
    return ERROR_NOT_FOUND;
}
