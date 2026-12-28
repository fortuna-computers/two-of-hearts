/* Introspection of the emulator's own drivers and the kernel's modules: all of it fits. */
#include "introspection.h"

#include "driver.h"
#include "fs.h"
#include "kshell.h"
#include "pc-link/pc-link.h"
#include "pc.h"
#include "process.h"
#include "ramdisk.h"
#include "rom.h"
#include "test.h"
#include "resolver.h"

/* ---- Everything fits ---- */

/* A program would see the text cut, and couldn't ask for what has such a name. */
static void check_fits(const char *found, const char *text, const char *where)
{
    if (strcmp(found, text ? text : "") == 0)
        return;
    test_print("too long for introspection.h, in ");
    test_print(where);
    test_print(": ");
    test_print(text ? text : "(nothing)");
    test_print("\n");
    CHECK(!"it fits");
}

static void check_field(const IntrospectionField *field, const Value *row, const char *where)
{
    size_t length = strlen(field->wanted);

    check_fits(field->name, row->name, where);
    check_fits(field->help, row->help, where);
    CHECK(length < 3 || strcmp(field->wanted + length - 3, "...") != 0);
}

static void check_values(Part *part)
{
    static IntrospectionValue answer;
    IntrospectionRequest request = { 0 };
    PartValue value;

    strcpy(request.part, part->name);
    for (; part_value_at(part, request.number, &value); request.number++) {
        CHECK(introspect(INTROSPECTION_VERSION, INTROSPECTION_VALUE, &request, sizeof request,
                         &answer, sizeof answer) == OK);
        check_field(&answer.field, value.row, part->name);
        if (value.row->type != VALUE_LIST)
            continue;
        unsigned count = 0;
        for (const Value *row = value.row->item; row->type != VALUE_END; row++, count++)
            CHECK(strlen(row->name) < sizeof(((IntrospectionItem *)0)->fields[0].name));
        CHECK(count <= sizeof(((IntrospectionItem *)0)->fields) /
                           sizeof(((IntrospectionItem *)0)->fields[0]));
    }
    CHECK(request.number > 0);
}

static void check_actions(Part *part)
{
    static IntrospectionAction answer;
    IntrospectionRequest request = { 0 };
    const Action *action;

    strcpy(request.part, part->name);
    for (; (action = part_action_at(part, request.number)) != NULL; request.number++) {
        CHECK(introspect(INTROSPECTION_VERSION, INTROSPECTION_ACTION, &request, sizeof request,
                         &answer, sizeof answer) == OK);
        check_fits(answer.name, action->name, part->name);
        check_fits(answer.help, action->help, part->name);
        for (uint32_t i = 0; i < answer.arguments_count; i++)
            check_field(&answer.arguments[i], &action->arguments[i], action->name);
    }
}

static void test_all_fits(void)
{
    static IntrospectionPart answer;
    IntrospectionRequest request = { 0 };

    for (Part *part = part_next(NULL); part; part = part_next(part)) {
        CHECK(introspect(INTROSPECTION_VERSION, INTROSPECTION_PART, &request, sizeof request,
                         &answer, sizeof answer) == OK);
        check_fits(answer.name, part->name, "the parts");
        request.number++;
        if (strlen(part->name) >= sizeof request.part)
            continue;
        check_values(part);
        check_actions(part);
    }
    CHECK(request.number > 5);
}

/* As kernel/main.c. */
void kernel_main(void)
{
    processes_init();
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    pc_link_init(NULL);
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
    pc_link_start();

    test_all_fits();
    test_end();
}
