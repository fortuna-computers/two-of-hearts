/* Gives the kernel a request that isn't in the program's memory. */
#include "introspection.h"
#include "program.h"

static IntrospectionPart part;

int main(void)
{
    introspect(INTROSPECTION_VERSION, INTROSPECTION_PART, (const void *)8,
               sizeof(IntrospectionRequest), &part, sizeof part);
    return 0;
}
