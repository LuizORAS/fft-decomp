/* 0x800222ec: BIOS 0xa0:0x28 tail veneer. */
/* The port reaches no BIOS, and its compiler refuses the MIPS register this header reserves. */
#ifndef PORT
#    include "psx/abi_inline.h"
#endif
#include "psx/libapi.h"
#include "psx/libc.h"

/* The BIOS's bzero (table A, 0x28): fill `size` bytes at `destination` with 0 and return `destination`, or 0
 * for a size of 0 (psx-spx). The battle map loader clears its GNS records with it, and battle_map_load_data
 * compares that return value (QUIRKS.md). */
void* bzero(void* destination, s32 size) {
/* The port fills as the BIOS does: nothing, and 0 returned, when `destination` is 0 or `size` is not positive
 * (psx-spx). */
#ifdef PORT
    u8* to = destination;

    if (destination == 0 || size <= 0) {
        return 0;
    }
    for (; size > 0; size--) {
        *to++ = 0;
    }
    return destination;
#else
    PSYQ_BIOS_TAIL_CALL(PSYQ_BIOS_TABLE_A, PSYQ_BIOS_A_BZERO);
#endif
}
