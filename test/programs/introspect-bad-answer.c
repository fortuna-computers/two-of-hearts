/* Wants the kernel's answer in a constant, which isn't for writing. */
#include "introspection.h"
#include "program.h"

static const IntrospectionPart part = { .name = "constant" };

int main(void)
{
    static const IntrospectionRequest request;

    introspect(INTROSPECTION_VERSION, INTROSPECTION_PART, &request, sizeof request, (void *)&part,
               sizeof part);
    return 0;
}
