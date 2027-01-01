/* musl's src/temp/__randname.c. Changed: the kernel's random numbers, and not the clock. */
#include <stdlib.h>
#include "../../base2h/random.h"

/* This assumes that a check for the
   template size has already been made */
char *__randname(char *template)
{
	unsigned char r[6] = { 0 };
	int i;

	b2h_random(r, sizeof r); /* an error leaves a name as any other, which the caller checks */
	for (i=0; i<6; i++)
		template[i] = 'A'+(r[i]&15)+(r[i]&16)*2;

	return template;
}
