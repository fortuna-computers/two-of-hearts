#include "database.h"

#include <math.h>
#include <string.h>

#include "platform.h"
#include "resolver/bytes.h"
#include "resolver/db-file.h"
#include "resolver/db-open.h"
#include "resolver/json.h"
#include "resolver/open-wait.h"
#include "resolver/places.h"
#include "resolver/subscriptions.h"

/* ---- Opening and closing ---- */

static Error check_type(OpenResource *open, bool *is_file)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    ResourceType type = resource->type;
    resolver_end(open);
    *is_file = type == RESOURCE_FILE;
    return *is_file || type == RESOURCE_DATABASE || type == RESOURCE_FOLDER ? OK : ERROR_WRONG_TYPE;
}

/* What is new in it is freed by who called, also after an error. */
static Error open_values(Database *db, unsigned how, int *bad_line, uint32_t limit_ms)
{
    Error e = check_type(db->open, &db->is_file);

    if (e != OK)
        return e;
    if (!db->is_file && (how & OPEN_EMPTY))
        return ERROR_BAD_REQUEST;
    e = open_wait(db->open, limit_ms);
    if (e != OK || !db->is_file)
        return e;
    e = file_database_join(db->open);
    if (e != OK)
        return e;
    e = how & OPEN_EMPTY ? overlay_start_empty(&db->overlay)
                         : file_database_read(db->open, bad_line);
    if (e != OK)
        file_database_leave(db->open);
    return e;
}

Error db_open(const char *path, unsigned how, Database **db, int *bad_line, uint32_t limit_ms)
{
    int line = 0;

    *db = NULL;
    if (bad_line)
        *bad_line = 0;
    if ((how & OPEN_END) || ((how & OPEN_EMPTY) && !(how & OPEN_WRITE)))
        return ERROR_BAD_REQUEST;
    Database *new = mem_alloc(sizeof *new);
    if (!new)
        return ERROR_NO_MEMORY;
    *new = (Database){ .can_write = how & OPEN_WRITE, .users = 1 };
    lock_init(&new->lock);
    /* Emptying it waits for the flush, as any change. */
    Error e = resolver_open(path, how & ~(unsigned)OPEN_EMPTY, &new->open);
    if (e == OK) {
        e = open_values(new, how, &line, limit_ms);
        if (e != OK)
            resolver_close(new->open);
    }
    if (bad_line)
        *bad_line = line;
    if (e != OK) {
        mem_free(new);
        return e;
    }
    *db = new;
    return OK;
}

void database_hold(Database *db)
{
    atomic_fetch_add(&db->users, 1);
}

void database_release(Database *db)
{
    if (atomic_fetch_sub(&db->users, 1) > 1)
        return;
    file_database_leave(db->open);
    resolver_close(db->open);
    mem_free(db);
}

/* With the lock. */
static void forget_changes(Database *db)
{
    overlay_empty(&db->overlay);
    moves_empty(db);
}

bool db_may_write(const Database *db)
{
    return db->can_write;
}

OpenResource *database_resource(const Database *db)
{
    return db->open;
}

void db_undo(Database *db)
{
    lock(&db->lock);
    forget_changes(db);
    unlock(&db->lock);
}

/* A Keys may still use it. */
void db_abandon(Database *db)
{
    db_undo(db);
    database_release(db);
}

/* With the lock. */
static Error flush(Database *db)
{
    const DbChange *changes = db->overlay.changes.items;
    Resource *resource;
    Error e = moves_send(db);

    if (e != OK)
        return e;
    moves_lock(db);
    e = file_database_begin(db->open, &resource);
    if (e == OK) {
        if (!overlay_is_empty(&db->overlay)) {
            e = resource->update(resource, changes);
            if (e == OK)
                subscriptions_tell(resource, changes);
        }
        resolver_end(db->open);
    }
    moves_unlock(db);
    if (e == OK)
        forget_changes(db);
    return e;
}

Error db_flush(Database *db)
{
    lock(&db->lock);
    Error e = flush(db);
    unlock(&db->lock);
    return e;
}

Error db_close(Database *db)
{
    lock(&db->lock);
    Error e = overlay_is_empty(&db->overlay) ? OK : flush(db);
    unlock(&db->lock);
    db_abandon(db);
    return e;
}

/* ---- Reading ---- */

Error database_begin(Database *db, Resource **resource)
{
    lock(&db->lock);
    Error e = file_database_begin(db->open, resource);
    if (e != OK)
        unlock(&db->lock);
    return e;
}

void database_end(Database *db)
{
    resolver_end(db->open);
    unlock(&db->lock);
}

Error db_info(Database *db, Details *details)
{
    return resource_info(db->open, NULL, details);
}

static Error get(Database *db, const char *key, DbValue *value)
{
    Resource *resource;
    Error e = database_begin(db, &resource);

    if (e != OK)
        return e;
    e = overlay_get(&db->overlay, resource, key, value);
    database_end(db);
    return e;
}

/* The value of a key that isn't a text; of a text, only the type. */
static Error get_simple(Database *db, const char *key, DbValue *value)
{
    *value = (DbValue){ 0 };
    Error e = get(db, key, value);
    return db_text_is_cut(e, value, 0) ? OK : e;
}

Error db_get_type(Database *db, const char *key, DbType *type)
{
    DbValue value;
    Error e = get_simple(db, key, &value);

    if (e == OK)
        *type = value.type;
    return e;
}

Error db_get_bool(Database *db, const char *key, bool *boolean)
{
    DbValue value;
    Error e = get_simple(db, key, &value);

    if (e == OK && value.type != DB_BOOL)
        e = ERROR_WRONG_TYPE;
    if (e == OK)
        *boolean = value.boolean;
    return e;
}

Error db_get_int(Database *db, const char *key, int64_t *integer)
{
    DbValue value;
    Error e = get_simple(db, key, &value);

    if (e == OK && value.type != DB_INT)
        e = ERROR_WRONG_TYPE;
    if (e == OK)
        *integer = value.integer;
    return e;
}

Error db_get_decimal(Database *db, const char *key, double *decimal)
{
    DbValue value;
    Error e = get_simple(db, key, &value);

    if (e == OK && value.type != DB_DECIMAL && value.type != DB_INT)
        e = ERROR_WRONG_TYPE;
    if (e == OK)
        *decimal = value.type == DB_INT ? (double)value.integer : value.decimal;
    return e;
}

Error db_get_text(Database *db, const char *key, char *text, size_t size, size_t *needed)
{
    DbValue value = { .text = text, .text_size = size };
    Error e = get(db, key, &value);

    if (e == OK && value.type != DB_TEXT)
        return ERROR_WRONG_TYPE;
    if (needed && (e == OK || db_text_is_cut(e, &value, size)))
        *needed = value.text_size;
    return e;
}

Error db_get_comment(Database *db, const char *key, char *text, size_t size, size_t *needed)
{
    Resource *resource;
    Error e = database_begin(db, &resource);

    if (e != OK)
        return e;
    e = overlay_get_comment(&db->overlay, resource, key, text, size, needed);
    database_end(db);
    return e;
}

Error db_copy(Database *db, Node **root)
{
    Resource *resource;
    Error e = database_begin(db, &resource);

    *root = NULL;
    if (e != OK)
        return e;
    e = overlay_copy_tree(&db->overlay, resource, root);
    database_end(db);
    return e;
}

/* ---- Changing ---- */

Error database_check_module_change(const Resource *module, const DbChange *change)
{
    const DbValue *value = &change->value;

    if (change->action == DB_COMMENT)
        return module->get_comment ? OK : ERROR_NOT_SUPPORTED;
    if (change->action != DB_SET)
        return OK;
    if (value->type == DB_NULL)
        return ERROR_NOT_SUPPORTED;
    return value->type == DB_DECIMAL && !isfinite(value->decimal) ? ERROR_BAD_REQUEST : OK;
}

static Error check_change(const Database *db, Resource *resource, const DbChange *change)
{
    if (!db->can_write || !resource->update)
        return ERROR_FILE_READ_ONLY;
    if (change->action == DB_SET && change->value.type == DB_TEXT && !change->value.text)
        return ERROR_BAD_REQUEST;
    return db->is_file ? file_database_check(resource, change)
                       : database_check_module_change(resource, change);
}

static Error change(Database *db, const DbChange *change)
{
    Resource *resource;
    Error e = database_begin(db, &resource);

    if (e != OK)
        return e;
    e = check_change(db, resource, change);
    if (e == OK)
        e = overlay_change(&db->overlay, resource, change);
    database_end(db);
    return e;
}

Error db_change(Database *db, const DbChange *one)
{
    Error e = one->action == DB_MOVE ? overlay_check_move(one) : OK;

    return e == OK ? change(db, one) : e;
}

static Error set(Database *db, const char *key, DbValue value)
{
    return change(db, &(DbChange){ .action = DB_SET, .key = key, .value = value });
}

Error db_set_null(Database *db, const char *key)
{
    return set(db, key, (DbValue){ .type = DB_NULL });
}

Error db_set_bool(Database *db, const char *key, bool value)
{
    return set(db, key, (DbValue){ .type = DB_BOOL, .boolean = value });
}

Error db_set_int(Database *db, const char *key, int64_t value)
{
    return set(db, key, (DbValue){ .type = DB_INT, .integer = value });
}

Error db_set_decimal(Database *db, const char *key, double value)
{
    return set(db, key, (DbValue){ .type = DB_DECIMAL, .decimal = value });
}

Error db_set_text(Database *db, const char *key, const char *value)
{
    return set(db, key, (DbValue){ .type = DB_TEXT, .text = (char *)value });
}

Error db_set_empty(Database *db, const char *key, DbType type)
{
    if (type != DB_LIST && type != DB_OBJECT)
        return ERROR_BAD_REQUEST;
    return set(db, key, (DbValue){ .type = type });
}

Error db_set_comment(Database *db, const char *key, const char *text)
{
    return change(db, &(DbChange){ .action = DB_COMMENT, .key = key, .value.text = (char *)text });
}

Error db_remove(Database *db, const char *key)
{
    return change(db, &(DbChange){ .action = DB_REMOVE, .key = key });
}

/* ---- The action get ---- */

typedef struct {
    Names names; /* first */
    char *text;
    size_t size, used;
    bool has_names;
} Answer;

/* False: it doesn't fit, and the answer ends with "...". */
static bool add_text(Answer *answer, const char *text, size_t length)
{
    static const char more[] = "...";
    char *to = answer->text;
    bool fits = length < answer->size - answer->used;

    if (!fits)
        length = answer->size - answer->used - 1;
    memcpy(to + answer->used, text, length);
    answer->used += length;
    if (!fits && answer->size > sizeof more) {
        answer->used = answer->size - sizeof more;
        while (answer->used > 0 && ((unsigned char)to[answer->used] & 0xc0) == 0x80)
            answer->used--; /* not in the middle of a character */
        memcpy(to + answer->used, more, sizeof more - 1);
        answer->used += sizeof more - 1;
    }
    to[answer->used] = '\0';
    return fits;
}

static Error add_name(Names *names, const char *name, const Details *details)
{
    Answer *answer = (Answer *)names;
    const char *before = answer->has_names ? ", " : ": ";

    (void)details;
    answer->has_names = true;
    return add_text(answer, before, 2) && add_text(answer, name, strlen(name)) ? OK
                                                                                : ERROR_KEYS_END;
}

/* "object: type, size" */
static Error show_names(Database *db, const char *key, DbType type, Answer *answer)
{
    Resource *resource;
    Error e = database_begin(db, &resource);

    if (e != OK)
        return e;
    add_text(answer, type == DB_LIST ? "list" : "object", type == DB_LIST ? 4 : 6);
    e = overlay_list(&db->overlay, resource, key, &answer->names);
    database_end(db);
    if (e == OK && !answer->has_names)
        add_text(answer, ", empty", 7);
    return e == ERROR_KEYS_END ? OK : e;
}

/* As JSON writes it: a text in quotes, all in one line. */
static Error show_simple(Database *db, const char *key, DbType type, Answer *answer)
{
    Node *node = node_create(NULL, type);
    size_t size = 0;
    char *text;
    Error e = OK;

    if (!node)
        return ERROR_NO_MEMORY;
    if (type == DB_BOOL)
        e = db_get_bool(db, key, &node->boolean);
    else if (type == DB_INT)
        e = db_get_int(db, key, &node->integer);
    else if (type == DB_DECIMAL)
        e = db_get_decimal(db, key, &node->decimal);
    if (type == DB_TEXT && (e = db_get_text(db, key, NULL, 0, &size)) == ERROR_BAD_REQUEST) {
        node->text = mem_alloc(size);
        e = node->text ? db_get_text(db, key, node->text, size, NULL) : ERROR_NO_MEMORY;
    }
    if (e == OK)
        e = json_write(node, &text, &size);
    if (e == OK) {
        add_text(answer, text, size - 1); /* without its line end */
        mem_free(text);
    }
    node_free(node);
    return e;
}

Error database_show(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    const char *key = arguments[1].text;
    Answer to = { .names.add = add_name, .text = answer, .size = size };
    Database *db;
    DbType type;
    Error e = db_open(arguments[0].text, OPEN_READ, &db, NULL, 0);

    (void)part;
    if (e != OK)
        return e;
    if (strcmp(key, "/") == 0)
        key = "";
    e = db_get_type(db, key, &type);
    if (e == OK)
        e = type == DB_LIST || type == DB_OBJECT ? show_names(db, key, type, &to)
                                                 : show_simple(db, key, type, &to);
    db_close(db);
    if (e != OK && size > 0)
        answer[0] = '\0';
    return e;
}
