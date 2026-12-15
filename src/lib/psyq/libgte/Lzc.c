#include "psx/gte.h"
#include "psx/libgte.h"

/* Count the leading bits of `value` equal to its sign bit (LZCS; 1-32, psx-spx). csqrt calls it. */
s32 Lzc(s32 value) {
/* The port counts on PSY-Z's GTE. */
#ifdef PORT
    Psyz_GteDataWrite(PSYQ_GTE_DATA_LZCS, value);
    return Psyz_GteDataRead(PSYQ_GTE_DATA_LZCR);
#else
    s32 count;
    PSYQ_GTE_LZCS(value, count);
    return count;
#endif
}
