#include "psx/gte.h"
#include "psx/libgte.h"

/* The port's compiler refuses the MIPS registers these headers reserve. */
#ifndef PORT
#    include "psx/cpu_return_abi.h"
#    include "psx/cpu_return_zero_inline.h"
#endif

/* The square root of the 20.12 value `value`, as a 20.12 value, from the same table as SquareRoot0; 0 for 0.
 * The effect trajectories and launch speeds use it. */
s32 SquareRoot12(s32 value) {
/* The port counts the leading bits on PSY-Z's GTE and shifts as the PS1's code does: `value` by an even count to an
 * index of the table, and its entry back by half that count. */
#ifdef PORT
    s32 leading;
    s32 even;
    s32 normalized;
    s32 exponent;
    s32 factor;

    Psyz_GteDataWrite(PSYQ_GTE_DATA_LZCS, value);
    leading = Psyz_GteDataRead(PSYQ_GTE_DATA_LZCR);
    if (leading == 32) {
        return 0;
    }
    even = leading & ~1;
    normalized = even >= 24 ? (s32)((u32)value << (even - 24)) : value >> (24 - even);
    exponent = (19 - even) >> 1;
    factor = g_psyq_gte_sqrt_table[normalized - 64];
    if (exponent < 0) {
        return (u32)factor >> -exponent;
    }
    return (u32)factor << exponent;
#else
    register s32 odd __asm__("$8");
    register s32 exponent __asm__("$9");
    register s32 even_leading __asm__("$10");
    register s32 difference __asm__("$11");
    register s32 normalized __asm__("$12");
    register s32 factor __asm__("$13");
    register s32 limit __asm__("$1");
    register u32 table_base __asm__("$13");
    register s32 zero __asm__("$0");
    PSYQ_GTE_LZCS(value, psyq_cpu_return_value);
    PSYQ_CPU_SIGNED_CONSTANT(limit, 32);
    if (psyq_cpu_return_value == limit)
        goto zero_result;
    __asm__ volatile("" : : : "memory"); /* Keep the retail empty initial branch delay slot. */
    odd = psyq_cpu_return_value & 1;
    even_leading = -2;
    even_leading = psyq_cpu_return_value & even_leading;
    __asm__(""
        : "=r"(odd), "=r"(even_leading)
        : "0"(odd), "1"(even_leading)); /* Retail retains the parity scratch operation. */
    PSYQ_CPU_SIGNED_CONSTANT(exponent, 19);
    PSYQ_CPU_TRAP_SUB(exponent, exponent, even_leading);
    exponent >>= 1;
    PSYQ_CPU_TRAP_ADDI(difference, even_leading, -24);
    if (difference >= 0) {
        __asm__ volatile("" : : : "memory"); /* Preserve the empty BLTZ delay slot. */
        normalized = value << difference;
        PSYQ_CPU_SHARED_DELAY_BEGIN();
        if (zero == 0)
            goto normalized_ready;
    }
    difference = zero + 24;
    PSYQ_CPU_SHARED_DELAY_END();
    PSYQ_CPU_TRAP_SUB(difference, difference, even_leading);
    normalized = value >> difference;
normalized_ready:
    PSYQ_CPU_TRAP_ADDI(normalized, normalized, -64);
    normalized <<= 1;
    PSYQ_GTE_TABLE_HIGH_PAIRED(table_base, g_psyq_gte_sqrt_table);
    table_base += normalized;
    __asm__("" : "=r"(table_base) : "0"(table_base)); /* Keep the low-half table load as the relocation target. */
    factor = *(s16*)table_base;                       /* Retail splits this symbol relocation across LUI and LH. */
    PSYQ_CPU_LOAD_WAIT();
    if (exponent < 0)
        goto negative_exponent;
    psyq_cpu_return_value = factor << exponent;
    __asm__ volatile("" : : "r"(psyq_cpu_return_value)); /* Retain the positive-result JR NOP. */
    goto* psyq_cpu_return_address;
negative_exponent:
    PSYQ_CPU_TRAP_SUB(exponent, zero, exponent);
    psyq_cpu_return_value = (u32)factor >> exponent;
    goto* psyq_cpu_return_address;
zero_result:
    PSYQ_CPU_RETURN_ZERO();
#endif
}

#ifndef PORT
PSYQ_CPU_RETURN_ZERO_END();
#endif
