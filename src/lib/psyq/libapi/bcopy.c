/* 0x800222dc: BIOS 0xa0:0x27 tail veneer. */
/* The port reaches no BIOS, and its compiler refuses the MIPS register this header reserves. */
#ifndef PORT
#    include "psx/abi_inline.h"
#endif
#include "psx/libapi.h"
#include "psx/libc.h"

/* The BIOS's bcopy (table A, 0x27): copy `size` bytes from `source` to `destination`, one byte at a time
 * (psx-spx: the ROM's copy and fill routines are slow). About 40 menu, card and overlay routines copy their
 * records with it. */
void* bcopy(const void* source, void* destination, int size) {
/* The port copies as psx-spx says the BIOS does: one byte at a time, nothing when `source` is 0 or `size` is
 * negative, and it returns `source`. */
#ifdef PORT
    const u8* from = source;
    u8* to = destination;

    if (source != 0) {
        for (; size > 0; size--) {
            *to++ = *from++;
        }
    }
    return (void*)source;
#else
    PSYQ_BIOS_TAIL_CALL(PSYQ_BIOS_TABLE_A, PSYQ_BIOS_A_BCOPY);
#endif
}
