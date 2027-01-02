/* posix.1: a value of each thread for each key. */
#include "threads.h"

#include <limits.h>
#include <stdlib.h>

typedef void Destructor(void *);

static void no_destructor(void *value)
{
    (void)value;
}

/* With the guard. NULL: free. */
static Destructor *keys[PTHREAD_KEYS_MAX];

static Destructor *destructor_of(pthread_key_t key)
{
    guard();

    Destructor *destructor = key < PTHREAD_KEYS_MAX ? keys[key] : NULL;

    unguard();
    return destructor;
}

PUBLIC int pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    pthread_key_t k = 0;

    guard();
    while (k < PTHREAD_KEYS_MAX && keys[k])
        k++;
    if (k < PTHREAD_KEYS_MAX) {
        keys[k] = destructor ? destructor : no_destructor;
        threads_forget_value(k);
    }
    unguard();
    if (k == PTHREAD_KEYS_MAX)
        return EAGAIN;
    *key = k;
    return 0;
}

PUBLIC int pthread_key_delete(pthread_key_t key)
{
    guard();

    const bool is_one = key < PTHREAD_KEYS_MAX && keys[key];

    if (is_one)
        keys[key] = NULL;
    unguard();
    return is_one ? 0 : EINVAL;
}

PUBLIC void *pthread_getspecific(pthread_key_t key)
{
    void **values = own_thread()->values;

    return values && key < PTHREAD_KEYS_MAX ? values[key] : NULL;
}

/* A thread has memory for values from the first one on. */
PUBLIC int pthread_setspecific(pthread_key_t key, const void *value)
{
    PosixThread *own = own_thread();

    if (key >= PTHREAD_KEYS_MAX || !destructor_of(key))
        return EINVAL;
    if (!own->values) {
        if (!value)
            return 0;

        void **values = calloc(PTHREAD_KEYS_MAX, sizeof *values);

        if (!values)
            return ENOMEM;
        guard(); /* pthread_key_create in another thread looks at them */
        own->values = values;
        unguard();
    }
    own->values[key] = (void *)value;
    return 0;
}

/* Whether there were any. */
static bool destroy_once(void **values)
{
    bool any = false;

    for (pthread_key_t key = 0; key < PTHREAD_KEYS_MAX; key++) {
        void *value = values[key];
        Destructor *destructor = value ? destructor_of(key) : NULL;

        values[key] = NULL;
        if (destructor && destructor != no_destructor) {
            destructor(value);
            any = true;
        }
    }
    return any;
}

/* A destructor may set other values, so again, some times at most. */
void destroy_values(PosixThread *own)
{
    for (int i = 0; i < PTHREAD_DESTRUCTOR_ITERATIONS; i++)
        if (!own->values || !destroy_once(own->values))
            break;
    guard();

    void **values = own->values;

    own->values = NULL;
    unguard();
    free(values);
}
