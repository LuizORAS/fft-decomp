#include "psx/gte.h"
#include "psx/libgte.h"

/* Load `matrix`'s translation into the GTE's translation vector, as callers of SetRotMatrix do. */
void SetTransMatrix(MATRIX* matrix) {
/* The port loads PSY-Z's GTE with the same words. */
#ifdef PORT
    gte_SetTransMatrix(matrix);
#else
    PSYQ_GTE_LOAD_TRANSLATION(matrix);
#endif
}
