/* The known networks in /settings/secrets, as wifi/NAME/password and its fixed address. */
#include <stdio.h>
#include <string.h>

#include "database.h"
#include "log.h"
#include "monocypher.h"
#include "net/internal.h"
#include "net/wifi.h"
#include "resolver/db-node.h"

#define SECRETS "/settings/secrets"
#define FOLDER "wifi" /* the key that all are in */

/* Of a network, or of one of its values. */
#define KEY_SIZE (sizeof FOLDER "/" + WIFI_KEY_SIZE + sizeof "/name_server")

static KnownNetwork *forgotten; /* taken out of the known ones, but maybe still in the file. Only the thread frees them */
static KnownNetwork *saving;    /* its values are being written now; it may be in `forgotten` already. Or NULL */

/* ---- Reading. In the thread, without net_lock ---- */

/* The passwords are in here. With a path instead of recursion, for the small stack. */
static void free_secrets(Node *root)
{
    struct {
        Node *node;
        size_t next;
    } path[DB_LEVELS + 1] = { { root, 0 } };

    for (int level = 0; level >= 0;) {
        Node *node = path[level].node;

        if (node_has_items(node) && path[level].next < node->count) {
            Node *inside = node->items[path[level].next++];

            level++;
            path[level].node = inside;
            path[level].next = 0;
            continue;
        }
        if (node->type == DB_TEXT && node->text)
            crypto_wipe(node->text, strlen(node->text));
        level--;
    }
    node_free(root);
}

/* False: it isn't right. Keys that aren't ours are left alone. */
static bool read_value(const Node *item, KnownNetwork *to, AddressTexts *texts)
{
    const char *text = item->type == DB_TEXT && item->text ? item->text : "";

    if (strcmp(item->name, "password") == 0) {
        if (item->type != DB_TEXT || strlen(text) >= WIFI_PASSWORD_SIZE)
            return false;
        strcpy(to->password, text);
        return true;
    }
    if (!address_is_key(item->name))
        return true;
    DbValue value = { .type = item->type };
    if (item->type == DB_TEXT)
        value.text = (char *)text;
    else if (item->type == DB_INT)
        value.integer = item->integer;
    return address_texts_put(texts, item->name, &value) == OK;
}

/* NULL, or the key that is wrong. The name is right already. */
static const char *read_network(const Node *entry, KnownNetwork *to)
{
    AddressTexts texts = { 0 };
    bool any_address = false;

    for (size_t i = 0; i < entry->count; i++) {
        if (!read_value(entry->items[i], to, &texts))
            return entry->items[i]->name;
        any_address |= address_is_key(entry->items[i]->name);
    }
    if (!any_address)
        return NULL;
    if (!texts.prefix)
        texts.prefix = PREFIX_FIRST;
    return address_texts_read(&texts, WIFI_INTERFACE, &to->interface);
}

static void take_network(const Node *entry)
{
    if (strlen(entry->name) >= WIFI_NAME_SIZE || !wifi_name_is_right(entry->name)) {
        log_error("net", SECRETS ": a network in " FOLDER " is ignored: its name isn't right");
        return;
    }
    if (entry->type != DB_OBJECT) {
        log_error("net", SECRETS ": " FOLDER "/%s is ignored: it isn't a network", entry->name);
        return;
    }
    KnownNetwork read = { .interface = wifi_automatic };
    const char *wrong = read_network(entry, &read);
    if (wrong) {
        log_error("net", SECRETS ": the network " FOLDER "/%s is ignored: its %s isn't right", entry->name, wrong);
    } else {
        strcpy(read.name, entry->name);
        lock(&net_lock);
        Error e = known_add_saved(&read);
        unlock(&net_lock);
        if (e != OK)
            log_error("net", "Wi-Fi: %s, which was saved, isn't known: %s", entry->name, error_text(e));
    }
    crypto_wipe(&read, sizeof read);
}

void wifi_saved_read(void)
{
    Database *db;
    Node *root;
    Error e = db_open(SECRETS, OPEN_READ, &db, NULL, 0);

    if (e == OK) {
        e = db_copy(db, &root);
        db_abandon(db);
    }
    if (e != OK) {
        log_error("net", "the known Wi-Fi networks can't be read: %s", error_text(e));
        return;
    }
    size_t position = root->type == DB_OBJECT ? node_find(root, FOLDER) : root->count;
    if (position < root->count) {
        const Node *networks = root->items[position];

        if (networks->type != DB_OBJECT)
            log_error("net", SECRETS ": " FOLDER " is ignored: it isn't a list of networks by name");
        for (size_t i = 0; networks->type == DB_OBJECT && i < networks->count; i++)
            take_network(networks->items[i]);
    }
    free_secrets(root);
}

/* ---- Writing. In the thread, without net_lock ---- */

/* As an object. What it has already stays. */
static Error make_object(Database *db, const char *key)
{
    DbType type;
    Error e = db_get_type(db, key, &type);

    if (e == ERROR_NOT_FOUND || (e == OK && type != DB_OBJECT && strcmp(key, FOLDER) != 0))
        return db_set_empty(db, key, DB_OBJECT);
    return e;
}

/* "" takes it away. */
static Error put_text(Database *db, const char *network, const char *name, const char *text)
{
    char key[KEY_SIZE];

    snprintf(key, sizeof key, "%s/%s", network, name);
    if (*text)
        return db_set_text(db, key, text);
    Error e = db_remove(db, key);
    return e == ERROR_NOT_FOUND ? OK : e;
}

static Error put_prefix(Database *db, const char *network, unsigned prefix)
{
    char key[KEY_SIZE];

    if (!prefix)
        return put_text(db, network, "prefix", "");
    snprintf(key, sizeof key, "%s/prefix", network);
    return db_set_int(db, key, prefix);
}

static void write_key(const char *name, char key[KEY_SIZE])
{
    char written[WIFI_KEY_SIZE];

    snprintf(key, KEY_SIZE, FOLDER "/%s", wifi_key(name, written));
}

static Error write_network(const KnownNetwork *k)
{
    char network[KEY_SIZE];
    AddressTexts texts;
    Database *db;
    Error e = db_open(SECRETS, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    write_key(k->name, network);
    address_texts_show(&k->interface, &texts);
    e = make_object(db, FOLDER);
    if (e == OK)
        e = make_object(db, network);
    if (e == OK)
        e = put_text(db, network, "password", k->password);
    if (e == OK)
        e = put_text(db, network, "address", texts.address);
    if (e == OK)
        e = put_prefix(db, network, texts.prefix);
    if (e == OK)
        e = put_text(db, network, "gateway", texts.gateway);
    if (e == OK)
        e = put_text(db, network, "name_server", texts.name_server);
    if (e == OK)
        e = db_flush(db);
    db_abandon(db);
    return e;
}

static Error erase_network(const char *name)
{
    char network[KEY_SIZE];
    Database *db;
    Error e = db_open(SECRETS, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    write_key(name, network);
    e = db_remove(db, network);
    if (e == OK)
        e = db_flush(db);
    db_abandon(db);
    return e;
}

/* ---- What waits to be saved. With net_lock, which is only left during the writing ---- */

void wifi_saved_let_go(KnownNetwork *k)
{
    k->removed = true;
    crypto_wipe(k->password, sizeof k->password);
    crypto_wipe(k->new_password, sizeof k->new_password);
    if (k->in_file || saving == k) {
        k->next = forgotten;
        forgotten = k;
    } else {
        mem_free(k);
    }
}

/* Without the card the file isn't there either, and then "not found" is all that is known. */
static void erase_forgotten(void)
{
    KnownNetwork *k = forgotten;

    forgotten = k->next;
    if (!k->in_file) { /* it was removed during a save, which failed */
        mem_free(k);
        return;
    }
    unlock(&net_lock);
    Error e = erase_network(k->name);
    if (e != OK)
        log_error("net", "Wi-Fi: %s isn't removed from " SECRETS ", and may be back at the next start: %s", k->name,
                  error_text(e));
    mem_free(k);
    lock(&net_lock);
}

static void save(KnownNetwork *k)
{
    KnownNetwork copy = *k;

    k->to_save = false;
    saving = k;
    unlock(&net_lock);
    Error e = write_network(&copy);
    crypto_wipe(copy.password, sizeof copy.password);
    crypto_wipe(copy.new_password, sizeof copy.new_password);
    lock(&net_lock);
    saving = NULL;
    if (e != OK) {
        log_error("net", "Wi-Fi: %s isn't saved: %s", copy.name, error_text(e));
        return;
    }
    k->in_file = true;
    if (!k->removed && !k->to_save) /* or it changed again */
        known_set_saved(k, true);
}

bool wifi_saved_follow(void)
{
    KnownNetwork *k = known_networks;

    if (forgotten) { /* first: one with the same name may be back already */
        erase_forgotten();
        return true;
    }
    while (k && !k->to_save)
        k = k->next;
    if (k)
        save(k);
    return k != NULL;
}
