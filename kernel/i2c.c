/* /dev/i2c: the chips on the I2C bus, each a folder with its registers, as a block, and its plain
 * bytes, as a stream.
 * Full description: doc/internals/i2c.md */
#include "devices/i2c.h"

#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "resolver.h"

/* The addresses outside these are reserved. */
#define FIRST_ADDRESS 0x08
#define LAST_ADDRESS 0x77
#define ADDRESS_LENGTH 4 /* "0x68" */

#define REGISTERS 256 /* of each chip: the number of one is a byte */

typedef enum { CHIP_FOLDER, CHIP_REGISTERS, CHIP_DATA, CHIP_THINGS } ThingKind;

/* What is open of a chip: from the first open until the last close. The one with the address THE_BUS
 * is the folder of them all. */
#define THE_BUS 0
typedef struct Chip Chip;
typedef struct {
    Resource resource; /* first */
    Chip *chip;
    bool open;
} Thing;
struct Chip {
    uint8_t address;
    Thing things[CHIP_THINGS];
    Chip *next;
};

static Lock i2c_lock; /* covers all that follows, but not the chips */
static Device *device; /* NULL: there is no bus now */
static Driver *driver; /* of the last device; NULL: there never was one */
static bool has_bus;
static unsigned open_chips, exchanges;

static Chip *chips; /* only of open_inside and close_thing, which take turns */

/* ---- The bus ---- */

static void added_event(Device *d)
{
    lock(&i2c_lock);
    bool first = !device;
    if (first) {
        device = d;
        driver = d->driver;
        has_bus = true;
    }
    unlock(&i2c_lock);
    if (!first)
        log_info("i2c", "%s: ignored, there is a bus already", d->name);
}

/* The driver stays, so that a request can wait for its restart. */
static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&i2c_lock);
    if (device == d) {
        device = NULL;
        has_bus = false;
    }
    unlock(&i2c_lock);
}

static I2cEvents events = { .common = { "i2c", added_event, removed_event } };

static Driver *current_driver(void)
{
    lock(&i2c_lock);
    Driver *d = driver;
    unlock(&i2c_lock);
    return d;
}

/* The device may be gone for a moment, but only its driver matters. Not without any driver. */
static bool is_own(uint8_t address)
{
    const Device any = { .driver = current_driver() };

    return i2c_is_own_chip(&any, address);
}

/* One exchange, as in i2c_exchange. */
typedef struct {
    uint8_t address;
    const void *out;
    size_t out_size;
    void *in;
    size_t in_size;
    bool once; /* it changes the chip, which may have acted on it also if it didn't answer */
} Request;

static Error ask_once(const Request *r)
{
    lock(&i2c_lock);
    Device *d = device;
    Error e = d ? device_begin(d) : ERROR_GONE;
    if (e == OK)
        exchanges++;
    unlock(&i2c_lock);
    if (e != OK)
        return e;
    e = i2c_exchange(d, r->address, r->out, r->out_size, r->in, r->in_size);
    device_end(d);
    return e;
}

/* A bus that doesn't answer is restarted, also for what isn't asked again. ERROR_GONE means that
 * nothing was sent. */
static Error ask(const Request *r)
{
    Driver *d = current_driver();
    bool again;
    Error e;

    if (!d)
        return ERROR_GONE;
    Recovery recovery = recovery_begin(d);
    do {
        e = ask_once(r);
        again = driver_retry(&recovery, e) && (!r->once || e == ERROR_GONE);
    } while (again);
    return e;
}

static Error ask_whether_there(uint8_t address)
{
    return ask(&(Request){ .address = address });
}

/* ---- The registers of a chip ---- */

static uint8_t address_of(const Resource *resource)
{
    return ((const Thing *)resource)->chip->address;
}

static Error read_registers(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    uint8_t number = (uint8_t)position;

    *got = 0;
    if (position >= REGISTERS || size == 0)
        return OK;
    if (size > REGISTERS - position)
        size = (size_t)(REGISTERS - position);
    Error e = ask(&(Request){ .address = address_of(resource), .out = &number, .out_size = 1,
                              .in = to, .in_size = size });
    if (e == OK)
        *got = size;
    return e;
}

static Error write_registers(Resource *resource, uint64_t position, const void *from, size_t size,
                             size_t *written)
{
    uint8_t bytes[1 + REGISTERS]; /* the number of the first, and what goes there */

    *written = 0;
    if (size == 0)
        return OK;
    if (position >= REGISTERS || size > REGISTERS - position)
        return ERROR_FILE_TOO_BIG;
    bytes[0] = (uint8_t)position;
    memcpy(bytes + 1, from, size);
    Error e = ask(&(Request){ .address = address_of(resource), .out = bytes, .out_size = 1 + size,
                              .once = true });
    if (e == OK)
        *written = size;
    return e;
}

static Error size_of_registers(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = REGISTERS;
    return OK;
}

/* ---- The plain bytes of a chip: always ready ---- */

static Error read_data(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                       char *sender)
{
    (void)position;
    (void)sender;
    *got = 0;
    if (!to || size == 0)
        return OK;
    if (size > I2C_SIZE_MAX)
        size = I2C_SIZE_MAX;
    Error e = ask(&(Request){ .address = address_of(resource), .in = to, .in_size = size });
    if (e == OK)
        *got = size;
    return e;
}

/* All or nothing: the chip would take a second piece as a new command. */
static Error write_data(Resource *resource, const void *from, size_t size, size_t *written)
{
    *written = 0;
    if (!from || size == 0)
        return OK;
    if (size > I2C_SIZE_MAX)
        return ERROR_BAD_REQUEST;
    Error e = ask(&(Request){ .address = address_of(resource), .out = from, .out_size = size,
                              .once = true });
    if (e == OK)
        *written = size;
    return e;
}

/* ---- The folders ---- */

static const char names_of_things[CHIP_THINGS][10] = { "", "registers", "data" };

static Error list_chip(uint8_t address, Names *names)
{
    Details registers = { .type = RESOURCE_BLOCK, .size = REGISTERS };
    Details data = { .type = RESOURCE_STREAM };

    registers.read_only = data.read_only = is_own(address);
    Error e = names_add(names, names_of_things[CHIP_REGISTERS], &registers);
    return e == OK ? names_add(names, names_of_things[CHIP_DATA], &data) : e;
}

/* Asks every address, each time, so that what was plugged in appears. */
static Error list_chips(Names *names)
{
    char name[ADDRESS_LENGTH + 1];

    if (!current_driver())
        return OK;
    for (uint8_t address = FIRST_ADDRESS; address <= LAST_ADDRESS; address++) {
        Error e = ask_whether_there(address);

        if (e == ERROR_I2C_NOBODY)
            continue;
        if (e == OK) {
            snprintf(name, sizeof name, "0x%02x", address);
            e = names_add(names, name, &(Details){ .type = RESOURCE_FOLDER,
                                                   .read_only = is_own(address) });
        }
        if (e != OK)
            return e;
    }
    return OK;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    uint8_t address = address_of(resource);

    if (*inside)
        return ERROR_NOT_FOUND;
    return address == THE_BUS ? list_chips(names) : list_chip(address, names);
}

/* ---- Opening ---- */

static int hex_digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* Only "0x68", so that each chip has one name. */
static bool read_address(const char *name, uint8_t *address)
{
    if (name[0] != '0' || name[1] != 'x')
        return false;
    int high = hex_digit(name[2]);
    int low = high < 0 ? -1 : hex_digit(name[3]);
    if (low < 0 || (name[ADDRESS_LENGTH] && name[ADDRESS_LENGTH] != '/'))
        return false;
    *address = (uint8_t)(high * 16 + low);
    return *address >= FIRST_ADDRESS && *address <= LAST_ADDRESS;
}

/* Looks only at the text. */
static Error read_path(const char *inside, uint8_t *address, ThingKind *kind)
{
    if (!read_address(inside, address))
        return ERROR_FILE_NOT_FOUND;
    *kind = CHIP_FOLDER;
    if (!inside[ADDRESS_LENGTH])
        return OK;
    const char *name = inside + ADDRESS_LENGTH + 1;
    for (*kind = CHIP_REGISTERS; *kind < CHIP_THINGS; ++*kind) {
        size_t length = strlen(names_of_things[*kind]);

        if (strncmp(name, names_of_things[*kind], length) != 0)
            continue;
        if (!name[length])
            return OK;
        if (name[length] == '/')
            return ERROR_FILE_NOT_FOLDER;
    }
    return ERROR_FILE_NOT_FOUND;
}

static void count_chip(int change)
{
    lock(&i2c_lock);
    open_chips += (unsigned)change;
    unlock(&i2c_lock);
}

static void close_thing(Resource *resource);

/* Not from a constant table: that would have pointers, and take memory also without a bus. */
static void set_functions(Resource *resource, ThingKind kind)
{
    *resource = (Resource){ .close = close_thing };
    switch (kind) {
    case CHIP_REGISTERS:
        resource->type = RESOURCE_BLOCK;
        resource->read_at = read_registers;
        resource->write_at = write_registers;
        resource->size = size_of_registers;
        break;
    case CHIP_DATA:
        resource->type = RESOURCE_STREAM;
        resource->read = read_data;
        resource->write = write_data;
        break;
    default:
        resource->type = RESOURCE_FOLDER;
        resource->list = list_folder;
    }
}

/* The one that is open, or a new one. NULL without memory. */
static Chip *find_chip(uint8_t address)
{
    Chip *c = chips;

    while (c && c->address != address)
        c = c->next;
    if (c)
        return c;
    c = mem_alloc(sizeof *c);
    if (!c)
        return NULL;
    *c = (Chip){ .address = address, .next = chips };
    for (int i = 0; i < CHIP_THINGS; i++) {
        c->things[i].chip = c;
        set_functions(&c->things[i].resource, (ThingKind)i);
    }
    chips = c;
    if (address != THE_BUS)
        count_chip(1);
    return c;
}

static void close_thing(Resource *resource)
{
    Thing *thing = (Thing *)resource;
    Chip *c = thing->chip, **link = &chips;

    thing->open = false;
    for (int i = 0; i < CHIP_THINGS; i++)
        if (c->things[i].open)
            return;
    while (*link != c)
        link = &(*link)->next;
    *link = c->next;
    if (c->address != THE_BUS)
        count_chip(-1);
    mem_free(c);
}

static Error give(uint8_t address, ThingKind kind, Resource **resource)
{
    Chip *c = find_chip(address);

    if (!c)
        return ERROR_NO_MEMORY;
    c->things[kind].open = true;
    *resource = &c->things[kind].resource;
    return OK;
}

static Error open_chip(const char *inside, unsigned how, Resource **resource)
{
    uint8_t address;
    ThingKind kind;
    Error e = read_path(inside, &address, &kind);

    if (e != OK)
        return e;
    if (!current_driver())
        return ERROR_FILE_NOT_FOUND;
    e = ask_whether_there(address);
    if (e != OK)
        return e == ERROR_I2C_NOBODY ? ERROR_FILE_NOT_FOUND : e;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (kind != CHIP_FOLDER && (how & OPEN_WRITE) && is_own(address))
        return ERROR_FILE_READ_ONLY;
    return give(address, kind, resource);
}

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    if (*inside)
        return open_chip(inside, how, resource);
    return how & OPEN_NEW ? ERROR_FILE_EXISTS : give(THE_BUS, CHIP_FOLDER, resource);
}

/* ---- The part ---- */

static const Value values[] = {
    { "bus", VALUE_BOOL, &has_bus, .help = "there is one now" },
    { "open_chips", VALUE_UNSIGNED, &open_chips, .help = "chips that somebody has open" },
    { "exchanges", VALUE_UNSIGNED, &exchanges, .help = "asked of the bus by this module" },
    { 0 },
};

static Part part = { .name = "i2c", .lock = &i2c_lock, .values = values };

/* /dev/i2c is there also without a bus, and is never taken away: that would wait for the calls
 * inside it, and one of those may be waiting for the driver's restart. */
static void i2c_init(void)
{
    lock_init(&i2c_lock);
    part_register(&part);
    events_register(&events.common);
    if (!resolver_add("i2c", open_inside, NULL))
        kernel_crash("no memory for /dev/i2c");
}

MODULE(i2c_init);
