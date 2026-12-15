#ifndef PSX_GTE_H
#define PSX_GTE_H

/* The gte_* operations of the game's code: inline GTE instructions on the
 * PS1, PSY-Z's GTE in the port. */
#ifdef PORT
#    include "psx/gte_port.h"
#else
#    include "psx/gte_inline.h"
#    include "psx/gte_inline_split.h"
#endif

#endif
