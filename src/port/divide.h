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
 * On x86-64 (PORT_X86_64, from CMakeLists.txt) a push takes 8 bytes: the
 * whole register that holds the divisor, or the divisor in memory and the 4
 * bytes after it. divide.c reads the low 4 alone.
 *
 * Another CPU needs macros of its own here. AArch64's sdiv and udiv need only
 * the quotient by zero, since the remainder is taken back from it (msub), and
 * must leave the flags as they are. */
#ifdef PORT_X86_64
__asm__(".macro port_push_if half, whole, divisor:vararg\n"
        ".ifc \\half,\\divisor\n"
        "\tpushq \\whole\n"
        "\t.set port_pushed, 1\n"
        ".endif\n"
        ".endm\n"
        ".macro port_push_divisor divisor:vararg\n"
        "\t.set port_pushed, 0\n"
        "\tport_push_if %eax, %rax, \\divisor\n"
        "\tport_push_if %ebx, %rbx, \\divisor\n"
        "\tport_push_if %ecx, %rcx, \\divisor\n"
        "\tport_push_if %edx, %rdx, \\divisor\n"
        "\tport_push_if %esi, %rsi, \\divisor\n"
        "\tport_push_if %edi, %rdi, \\divisor\n"
        "\tport_push_if %ebp, %rbp, \\divisor\n"
        "\tport_push_if %r8d, %r8, \\divisor\n"
        "\tport_push_if %r9d, %r9, \\divisor\n"
        "\tport_push_if %r10d, %r10, \\divisor\n"
        "\tport_push_if %r11d, %r11, \\divisor\n"
        "\tport_push_if %r12d, %r12, \\divisor\n"
        "\tport_push_if %r13d, %r13, \\divisor\n"
        "\tport_push_if %r14d, %r14, \\divisor\n"
        "\tport_push_if %r15d, %r15, \\divisor\n"
        ".ifeq port_pushed\n"
        "\tpushq \\divisor\n"
        ".endif\n"
        ".endm\n"
        ".macro idivl divisor:vararg\n"
        "\tport_push_divisor \\divisor\n"
        "\tcall port_divide_signed\n"
        ".endm\n"
        ".macro divl divisor:vararg\n"
        "\tport_push_divisor \\divisor\n"
        "\tcall port_divide_unsigned\n"
        ".endm\n");
#else
__asm__(".macro idivl divisor:vararg\n"
        "\tpushl \\divisor\n"
        "\tcall port_divide_signed\n"
        ".endm\n"
        ".macro divl divisor:vararg\n"
        "\tpushl \\divisor\n"
        "\tcall port_divide_unsigned\n"
        ".endm\n");
#endif
