/* base2h: a name, such as that of a network, written as a part of a database's key: doc/internals/database.md "Keys".
 * The names that a database lists are already plain, so nothing here reads them back. */
#ifndef BASE2H_KEY_TEXT_H
#define BASE2H_KEY_TEXT_H

/* A "~" becomes "~0" and a "/" "~1". The name isn't empty. key has room for twice the name, and the zero. */
void key_text_write(const char *name, char *key);

#endif
