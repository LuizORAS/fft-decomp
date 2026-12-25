/* The game's divisions give the R3000's results in the port. The R3000 never
 * traps: by zero the quotient is -1 (1 for a negative dividend; 0xffffffff
 * for divu) and the remainder the dividend, and 0x80000000 by -1 gives
 * 0x80000000 and 0. The x86 stops the program on each of these, and AArch64
 * gives a quotient of 0 by zero.
 *
 * CMakeLists.txt includes this first in every source of the game. The
 * compiler writes a division as one instruction, idivl or divl, which these
 * assembler macros of the same names make a call of divide.c's functions.
 * make build EDITION=port fails on a division the CPU would still do (an
 * 8-bit one, divb, has no macro), and the twin test compares the forms of
 * test/divisions.c with the PS1's.
 *
 * What the compiler works out without a division stays its own: x / x, 0 / x,
 * 1 / x and a divisor of one bit. The game has one, the height's speed in
 * battle_unit_animate_slide_back_from_target, 0 over a time that no
 * animation file gives as 0.
 *
 * Another CPU needs macros of its own here. AArch64's sdiv and udiv need only
 * the quotient by zero, since the remainder is taken back from it (msub), and
 * must leave the flags as they are. */
__asm__(".macro idivl divisor:vararg\n"
        "\tpushl \\divisor\n"
        "\tcall port_divide_signed\n"
        ".endm\n"
        ".macro divl divisor:vararg\n"
        "\tpushl \\divisor\n"
        "\tcall port_divide_unsigned\n"
        ".endm\n");
