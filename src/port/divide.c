/* The game's divisions (divide.h), called in the place of the x86's idivl and
 * divl with the same registers: the dividend in %eax, the quotient back in
 * %eax and the remainder in %edx, no other register changed. The divisor is
 * on the stack, and the call takes it off. */
#if !defined(__i386__) && !defined(__x86_64__)
#    error "divide.c stands in for x86's divisions only"
#endif

/* The divisor, above the return address, and what the return takes off. */
#ifdef __x86_64__
#    define DIVISOR "8(%rsp)"
#    define RETURN  "ret $8\n"
#else
#    define DIVISOR "4(%esp)"
#    define RETURN  "ret $4\n"
#endif

__asm__(".text\n"
        ".globl port_divide_signed\n"
        "port_divide_signed:\n"
        "\tcmpl $0, " DIVISOR "\n"
        "\tje 1f\n"
        "\tcmpl $-1, " DIVISOR "\n"
        "\tje 2f\n"
        "\tcltd\n"
        "\tidivl " DIVISOR "\n"
        "\t" RETURN
        /* By zero: -1, or 1 for a negative dividend, and the dividend. */
        "1:\tmovl %eax, %edx\n"
        "\tsarl $31, %eax\n"
        "\taddl %eax, %eax\n"
        "\tnotl %eax\n"
        "\t" RETURN
        /* By -1: 0x80000000 stays itself. */
        "2:\tnegl %eax\n"
        "\txorl %edx, %edx\n"
        "\t" RETURN

        ".globl port_divide_unsigned\n"
        "port_divide_unsigned:\n"
        "\tcmpl $0, " DIVISOR "\n"
        "\tje 1f\n"
        "\txorl %edx, %edx\n"
        "\tdivl " DIVISOR "\n"
        "\t" RETURN "1:\tmovl %eax, %edx\n"
        "\tmovl $-1, %eax\n"
        "\t" RETURN);
