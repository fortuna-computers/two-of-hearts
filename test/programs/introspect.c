/* Goes through all the parts as a debugging program would, changes one and restarts it. Ends with
 * 0, or with the number of the first step that failed. */
#include "introspection.h"
#include "program.h"

static IntrospectionRequest request;
static IntrospectionPart part;
static IntrospectionValue value;
static IntrospectionItem item;
static IntrospectionAction action;
static IntrospectionText text;

#define ASK(operation, answer)                                                                \
    introspect(INTROSPECTION_VERSION, INTROSPECTION_##operation, &request, sizeof request,    \
               &(answer), sizeof(answer))

static void set_text(char *to, const char *from)
{
    while ((*to++ = *from++) != '\0')
        ;
}

static int equal(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void ask_about(const char *part_name, const char *name)
{
    request = (IntrospectionRequest){ 0 };
    set_text(request.part, part_name);
    set_text(request.name, name);
}

static void step_failed(int step)
{
    program_exit(step);
}

static void read_list(void)
{
    Error e;

    for (request.item = 0; (e = ASK(ITEM, item)) == OK; request.item++)
        if (item.count == 0 || !item.fields[0].name[0])
            step_failed(1);
    if (e != ERROR_NOT_FOUND)
        step_failed(2);
}

static void read_part(void)
{
    Error e;

    ask_about(part.name, "");
    for (request.number = 0; (e = ASK(VALUE, value)) == OK; request.number++) {
        if (!value.field.name[0] || value.field.type == 0)
            step_failed(3);
        if (value.field.type == INTROSPECTION_LIST)
            read_list();
    }
    if (e != ERROR_NOT_FOUND || request.number == 0)
        step_failed(4);
    for (request.number = 0; (e = ASK(ACTION, action)) == OK; request.number++)
        if (!action.name[0])
            step_failed(5);
    if (e != ERROR_NOT_FOUND || (part.is_driver && request.number == 0))
        step_failed(6);
}

int main(void)
{
    uint32_t number = 0, restarts;

    for (;; number++) {
        request = (IntrospectionRequest){ .number = number };
        if (ASK(PART, part) != OK)
            break;
        read_part();
    }
    if (number < 5)
        return 7;

    ask_about("sound", "volume");
    request.texts_count = 1;
    set_text(request.texts[0], "35");
    if (ASK(CHANGE, text) != OK || !equal(text.text, "35"))
        return 8;
    if (ASK(VALUE, value) != OK || !equal(value.text, "35") || !value.can_change)
        return 9;
    set_text(request.texts[0], "101");
    if (ASK(CHANGE, text) != ERROR_BAD_REQUEST ||
        !equal(text.text, "volume must be a number from 0 to 100"))
        return 10;

    ask_about("sound", "");
    if (ASK(PART, part) != OK)
        return 11;
    restarts = part.restarts;
    ask_about("sound", "restart");
    if (ASK(RUN, text) != OK)
        return 12;
    if (ASK(PART, part) != OK || part.restarts != restarts + 1 || !equal(part.state, "working"))
        return 13;

    if (introspect(INTROSPECTION_VERSION + 1, INTROSPECTION_PART, &request, sizeof request, &part,
                   sizeof part) != ERROR_OTHER_VERSION)
        return 14;
    return 0;
}
