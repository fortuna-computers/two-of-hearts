/* The addresses of an interface as programs write them, and what is right for a fixed one. No state.
 * Full description: doc/internals/net.md */
#ifndef NET_FIXED_ADDRESS_H
#define NET_FIXED_ADDRESS_H

#include "net/address.h"
#include "resolver/db-value.h"

#define PREFIX_MIN 1
#define PREFIX_MAX 30 /* more leaves no room for two computers */
#define PREFIX_FIRST 24 /* where a file has none */

typedef struct {
    char address[ADDRESS_SIZE], gateway[ADDRESS_SIZE], name_server[ADDRESS_SIZE]; /* "": none */
    unsigned prefix;                                                              /* 0: none */
} AddressTexts;

/* Their keys in a database, up to a NULL. */
extern const char *const address_keys[];
bool address_is_key(const char *key);

/* from NULL: all empty. */
void address_texts_show(const NetworkInterface *from, AddressTexts *to);

/* Puts the value of one key. ERROR_NOT_FOUND: another key; ERROR_BAD_REQUEST: its type, or what can never be
 * right. */
Error address_texts_put(AddressTexts *texts, const char *key, const DbValue *value);

/* Takes the value of one key away; that of `address` takes all. */
void address_texts_remove(AddressTexts *texts, const char *key);

/* ERROR_NOT_FOUND: it has none, or it is another key. */
Error address_texts_get(const AddressTexts *texts, const char *key, DbValue *value);

/* Makes the interface with this name and these fixed addresses. NULL, or the first key that is wrong. */
const char *address_texts_read(const AddressTexts *from, const char *interface, NetworkInterface *to);

#endif
