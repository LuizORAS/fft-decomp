#include "psx/gte.h"
#include "psx/libgte.h"

/* Return the cross product of the three screen points `a`, `b` and `c` (NCLIP); its sign tells which way the
 * triangle faces. battle_gfx_build_cursor_tile_glow uses it. */
long NormalClip(long a, long b, long c) {
/* The port runs the same GTE command on PSY-Z's GTE. */
#ifdef PORT
    gte_ldsxy3(a, b, c);
    gte_nclip();
    return Psyz_GteDataRead(PSYQ_GTE_DATA_MAC0);
#else
    long result;
    PSYQ_GTE_NORMALCLIP(a, b, c, result);
    return result;
#endif
}
