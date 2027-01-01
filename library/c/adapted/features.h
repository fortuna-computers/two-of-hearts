/* musl's src/include/features.h. Changed: `hidden` says nothing. Our libraries share some functions that in musl are
 * hidden inside the only one, such as __strchrnul. */
#ifndef FEATURES_H
#define FEATURES_H

#include "../../../third_party/musl/include/features.h"

#define weak __attribute__((__weak__))
#define hidden
#define weak_alias(old, new) \
	extern __typeof(old) new __attribute__((__weak__, __alias__(#old)))

#endif
