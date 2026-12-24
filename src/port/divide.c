/* The game's divisions (divide.h), called in the place of the x86's idivl and
 * divl with the same registers: the dividend in %eax, the quotient back in
 * %eax and the remainder in %edx, no other register changed. The divisor is
 * on the stack, and the call takes it off. */
#ifndef __i386__
#    error "divide.c stands in for 32-bit x86's divisions only"
#endif

__asm__(".text\n"
        ".globl port_divide_signed\n"
        "port_divide_signed:\n"
        "\tcmpl $0, 4(%esp)\n"
        "\tje 1f\n"
        "\tcmpl $-1, 4(%esp)\n"
        "\tje 2f\n"
        "\tcltd\n"
        "\tidivl 4(%esp)\n"
        "\tret $4\n"
        /* By zero: -1, or 1 for a negative dividend, and the dividend. */
        "1:\tmovl %eax, %edx\n"
        "\tsarl $31, %eax\n"
        "\taddl %eax, %eax\n"
        "\tnotl %eax\n"
        "\tret $4\n"
        /* By -1: 0x80000000 stays itself. */
        "2:\tnegl %eax\n"
        "\txorl %edx, %edx\n"
        "\tret $4\n"

        ".globl port_divide_unsigned\n"
        "port_divide_unsigned:\n"
        "\tcmpl $0, 4(%esp)\n"
        "\tje 1f\n"
        "\txorl %edx, %edx\n"
        "\tdivl 4(%esp)\n"
        "\tret $4\n"
        "1:\tmovl %eax, %edx\n"
        "\tmovl $-1, %eax\n"
        "\tret $4\n");
