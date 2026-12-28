/* The test of memory.c's fault handler. Each form of memory access through a
 * register the game's code compiles to (memory_forms.h, which make build
 * EDITION=port writes from the game's objects) runs twice: once by the CPU on
 * the RAM at 0x80000000 and once through a mirror, which the handler does
 * again. The registers, the flags and the RAM must agree. Then a call and a
 * jmp through a pointer in a mirror, the string instructions and the mirrors
 * past the RAM. On x86-64 the game's code has no call or jmp through memory,
 * whose pointer there has 8 bytes. With the argument "outside", a fault
 * outside the game's code, with "ram", a call into the PS1's RAM, and with
 * "stack", a thread of the game's code that passes the end of its stack
 * (threads.c), each of which stops the program with status 3. */
#ifndef _WIN32
#    define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#    include <windows.h>
#else
#    include <sys/mman.h>
#endif
#if defined(_WIN32) && !defined(__x86_64__)
#    define SYMBOL(name) "_" #name
#else
#    define SYMBOL(name) #name
#endif

#include "bridge.h"
#include "fft/port.h"
#include "memory.h"
#include "threads.h"

/* One form: an instruction whose memory operand has a register (base -1 for
 * an index alone). */
typedef struct memory_form {
    int length;
    uint8_t bytes[16];
    int base, index, scale;
    int32_t disp;
    const char* text;
} memory_form_t;

static const memory_form_t forms[] = {
#include "memory_forms.h"
};

/* The registers an instruction runs with and leaves, the stack pointer
 * aside. */
#ifdef __x86_64__
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI, REGISTERS = 16 };
#else
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI, REGISTERS };
#endif
typedef struct run_state {
    uintptr_t reg[REGISTERS];
    uintptr_t flags;
} run_state_t;

/* run_insn loads a state and jumps to code, whose instruction ends in a jmp
 * to run_back, which saves the state and returns. The x87 state starts the
 * same each time: two values on its stack. */
run_state_t* run_state;
uintptr_t run_stack, run_target;
void PORT_GAME_CALL run_insn(run_state_t* state, void* code);
void run_back(void);
/* clang-format off */
#ifdef __x86_64__
__asm__(
    ".text\n"
    ".globl run_insn\n"
    "run_insn:\n"
    "  push %rbp\n  push %rbx\n  push %r12\n  push %r13\n  push %r14\n  push %r15\n"
    "  mov %rsp, run_stack(%rip)\n  mov %rdi, run_state(%rip)\n  mov %rsi, run_target(%rip)\n"
    "  fninit\n  fld1\n  fldpi\n"
    "  push 128(%rdi)\n  popf\n"
    "  mov 0(%rdi), %rax\n  mov 8(%rdi), %rcx\n  mov 16(%rdi), %rdx\n  mov 24(%rdi), %rbx\n"
    "  mov 40(%rdi), %rbp\n  mov 48(%rdi), %rsi\n"
    "  mov 64(%rdi), %r8\n  mov 72(%rdi), %r9\n  mov 80(%rdi), %r10\n  mov 88(%rdi), %r11\n"
    "  mov 96(%rdi), %r12\n  mov 104(%rdi), %r13\n  mov 112(%rdi), %r14\n  mov 120(%rdi), %r15\n"
    "  mov 56(%rdi), %rdi\n"
    "  jmp *run_target(%rip)\n"
    ".globl run_back\n"
    "run_back:\n"
    "  push %rax\n  pushf\n"
    "  mov run_state(%rip), %rax\n"
    "  pop 128(%rax)\n  pop 0(%rax)\n"
    "  mov %rcx, 8(%rax)\n  mov %rdx, 16(%rax)\n  mov %rbx, 24(%rax)\n"
    "  mov %rbp, 40(%rax)\n  mov %rsi, 48(%rax)\n  mov %rdi, 56(%rax)\n"
    "  mov %r8, 64(%rax)\n  mov %r9, 72(%rax)\n  mov %r10, 80(%rax)\n  mov %r11, 88(%rax)\n"
    "  mov %r12, 96(%rax)\n  mov %r13, 104(%rax)\n  mov %r14, 112(%rax)\n  mov %r15, 120(%rax)\n"
    "  mov run_stack(%rip), %rsp\n"
    "  pop %r15\n  pop %r14\n  pop %r13\n  pop %r12\n  pop %rbx\n  pop %rbp\n"
    "  ret\n");
#else
__asm__(
    ".text\n"
    ".globl " SYMBOL(run_insn) "\n"
    SYMBOL(run_insn) ":\n"
    "  push %ebp\n  push %ebx\n  push %esi\n  push %edi\n"
    "  mov 20(%esp), %eax\n  mov 24(%esp), %ecx\n"
    "  mov %esp, " SYMBOL(run_stack) "\n  mov %eax, " SYMBOL(run_state) "\n  mov %ecx, " SYMBOL(run_target) "\n"
    "  fninit\n  fld1\n  fldpi\n"
    "  push 32(%eax)\n  popf\n"
    "  mov 4(%eax), %ecx\n  mov 8(%eax), %edx\n  mov 12(%eax), %ebx\n"
    "  mov 20(%eax), %ebp\n  mov 24(%eax), %esi\n  mov 28(%eax), %edi\n  mov 0(%eax), %eax\n"
    "  jmp *" SYMBOL(run_target) "\n"
    ".globl " SYMBOL(run_back) "\n"
    SYMBOL(run_back) ":\n"
    "  push %eax\n  pushf\n"
    "  mov " SYMBOL(run_state) ", %eax\n"
    "  pop 32(%eax)\n  pop 0(%eax)\n"
    "  mov %ecx, 4(%eax)\n  mov %edx, 8(%eax)\n  mov %ebx, 12(%eax)\n"
    "  mov %ebp, 20(%eax)\n  mov %esi, 24(%eax)\n  mov %edi, 28(%eax)\n"
    "  mov " SYMBOL(run_stack) ", %esp\n"
    "  pop %edi\n  pop %esi\n  pop %ebx\n  pop %ebp\n"
    "  ret\n");

/* The targets of the call and jmp tests: each sets eax, then returns to the
 * code after the call, or goes to run_back after the jmp. */
void called(void);
void jumped(void);
__asm__(
    ".globl " SYMBOL(called) "\n"
    SYMBOL(called) ":\n"
    "  mov $0x1234, %eax\n  ret\n"
    ".globl " SYMBOL(jumped) "\n"
    SYMBOL(jumped) ":\n"
    "  mov $0x5678, %eax\n  jmp " SYMBOL(run_back) "\n");
#endif
/* clang-format on */

#define RAM ((uint8_t*)(uintptr_t)0x80000000u)
/* The RAM the instructions address, which each run compares. */
#define WINDOW 0x1000
/* A null pointer's field: an address in the kernel area's mirror. */
#define LOW 0x400u
/* The flags an instruction leaves: OF, SF, ZF, AF, PF and CF. */
#define FLAGS_MASK 0x8D5u

static uint8_t* code;
static uint32_t seed = 12345;
/* The instructions compared so far. */
static int compared;

static uint32_t next_random(void) {
    seed = seed * 1103515245u + 12345u;
    return seed ^ (seed >> 16);
}

static run_state_t random_state(void) {
    run_state_t state;
    int i;
    for (i = 0; i < REGISTERS; i++) {
        state.reg[i] = next_random();
#ifdef __x86_64__
        state.reg[i] |= (uintptr_t)next_random() << 32;
#endif
    }
    state.flags = 0x202 | (next_random() & FLAGS_MASK);
    return state;
}

/* Writes an instruction to the code page, followed by jmp run_back. */
static void put_code(const uint8_t* bytes, int length) {
    int32_t back = (int32_t)((uintptr_t)run_back - ((uintptr_t)code + length + 5));
    memcpy(code, bytes, length);
    code[length] = 0xE9;
    memcpy(code + length + 1, &back, 4);
}

/* The flags to compare: an instruction of 4 bytes whose other operand is a
 * register in moved (add (%eax),%eax) computes with the moved value, whose
 * bit 31 is another, so its sign, carry and overflow are too. */
static uintptr_t compared_flags(const uint8_t* bytes, uint32_t moved) {
    int reg = 0;
    if (*bytes == 0x67) {
        bytes++;
    }
#ifdef __x86_64__
    if ((*bytes & 0xF0) == 0x40) {
        reg = (*bytes++ & 4) << 1;
    }
#endif
    /* add, or, adc, sbb, and, sub, xor and cmp between a register and memory;
     * one of 2 bytes starts with 0x66. */
    if (*bytes < 0x40 && ((*bytes & 7) == 1 || (*bytes & 7) == 3)) {
        reg |= (bytes[1] >> 3) & 7;
        if (moved & (1u << reg)) {
            return FLAGS_MASK & ~(uintptr_t)0x881;
        }
    }
    return FLAGS_MASK;
}

/* Runs an instruction twice: with shift added to the registers in moved, so
 * the CPU addresses the RAM itself, and as given, through a mirror that the
 * handler does again; 1 when they disagree. A moved register ends either
 * still moved (the address) or equal (a value the instruction wrote). */
static int compare(
    const char* text, const uint8_t* bytes, int length, run_state_t in, uint32_t moved, uintptr_t shift) {
    static uint8_t before[WINDOW], expected[WINDOW];
    run_state_t cpu = in, handled = in;
    uintptr_t flags = compared_flags(bytes, moved);
    int i, bad = 0;
    compared++;
    for (i = 0; i < REGISTERS; i++) {
        if (moved & (1u << i)) {
            cpu.reg[i] += shift;
        }
    }
    memcpy(before, RAM, WINDOW);
    put_code(bytes, length);
    run_insn(&cpu, code);
    memcpy(expected, RAM, WINDOW);
    memcpy(RAM, before, WINDOW);
    run_insn(&handled, code);
    for (i = 0; i < REGISTERS; i++) {
        if (i != ESP && handled.reg[i] != cpu.reg[i]
            && !((moved & (1u << i)) && handled.reg[i] == cpu.reg[i] - shift)) {
            bad = 1;
        }
    }
    if ((handled.flags & flags) != (cpu.flags & flags) || memcmp(RAM, expected, WINDOW) != 0) {
        bad = 1;
    }
    if (bad) {
        printf("MISMATCH %s\n", text);
        for (i = 0; i < REGISTERS; i++) {
            printf("  r%d in %p cpu %p handler %p\n", i, (void*)in.reg[i], (void*)cpu.reg[i], (void*)handled.reg[i]);
        }
        printf("  flags cpu %p handler %p, RAM %s\n", (void*)cpu.flags, (void*)handled.flags,
            memcmp(RAM, expected, WINDOW) ? "differs" : "agrees");
    }
    memcpy(RAM, before, WINDOW);
    return bad;
}

/* Each form of the game's code, its address in the kernel area's mirror (a
 * null pointer's field). */
static int test_forms(int* skipped) {
    int i, failed = 0;
    for (i = 0; i < (int)(sizeof forms / sizeof forms[0]); i++) {
        const memory_form_t* form = &forms[i];
        run_state_t state = random_state();
        uintptr_t shift = 0x80000000u, address = LOW;
        uint32_t moved = form->base < 0 ? 0 : 1u << form->base;
        int at = 0;
        if (form->base < 0) {
            /* index * scale: the index moves by 0x80000000 / scale. */
            int32_t value = ((int32_t)LOW - form->disp) / form->scale;
            state.reg[form->index] = (uintptr_t)(intptr_t)value;
            address = (uintptr_t)(form->disp + form->scale * value);
            shift = 0x80000000u / form->scale;
            moved = 1u << form->index;
        } else if (form->index == form->base) {
            /* base + base * scale is k times the register: an odd k moves the
             * address by 0x80000000 with the register, k = 2 by twice
             * 0x40000000. A 64-bit address does not wrap at 4 GiB, so there
             * an odd k reaches no RAM. */
            int32_t k = 1 + form->scale, value = ((int32_t)LOW - form->disp) / k;
            if (sizeof(uintptr_t) == 8 && k != 2 && form->bytes[0] != 0x67) {
                (*skipped)++;
                continue;
            }
            state.reg[form->base] = (uintptr_t)(intptr_t)value;
            address = (uintptr_t)(form->disp + k * value);
            shift = k == 2 ? 0x40000000u : 0x80000000u;
        } else {
            if (form->index >= 0) {
                state.reg[form->index] = 1;
            }
            state.reg[form->base] = LOW - (uintptr_t)(intptr_t)form->disp - (form->index >= 0 ? form->scale : 0);
        }
        while (form->bytes[at] == 0x66) {
            at++;
        }
        if ((form->bytes[at] == 0xF6 || form->bytes[at] == 0xF7) && ((form->bytes[at + 1] >> 3) & 7) >= 6) {
            /* div and idiv: a small dividend in edx:eax and a divisor that is
             * not 0, unless the address needs those registers. */
            if (form->base == EAX || form->base == EDX || form->index == EAX || form->index == EDX) {
                (*skipped)++;
                continue;
            }
            state.reg[EAX] = 0x10;
            state.reg[EDX] = 0;
            RAM[address] |= 0x41;
        }
        failed += compare(form->text, form->bytes, form->length, state, moved, shift);
    }
    return failed;
}

/* The accesses no form of the game's code covers: the other mirrors, a call
 * and a jmp through a pointer in a mirror and the string instructions. */
static int test_others(void) {
    static const uint8_t load[] = { 0x8B, 0x40, 0x0C };  /* mov 0xc(%eax),%eax */
    static const uint8_t store[] = { 0x89, 0x48, 0x0C }; /* mov %ecx,0xc(%eax) */
#ifdef __x86_64__
    static const uint8_t rep_movsq[] = { 0xF3, 0x48, 0xA5 };
    static const uint8_t addr32_rep_stosq[] = { 0x67, 0xF3, 0x48, 0xAB }; /* the game's code: rep stos %rax,(%edi) */
#else
    static const uint8_t call[] = { 0xFF, 0x50, 0x08 }; /* call *0x8(%eax) */
    static const uint8_t jmp[] = { 0xFF, 0x60, 0x08 };  /* jmp *0x8(%eax) */
#endif
    static const uint8_t rep_movsl[] = { 0xF3, 0xA5 }, movsb[] = { 0xA4 }, rep_stosl[] = { 0xF3, 0xAB },
                         lodsl[] = { 0xAD };
    static uint32_t buffer[16];
    const uintptr_t ram = 0x80000400u;
    run_state_t state = random_state();
    int failed = 0;

    state.reg[EAX] = 0x80200400u;
    failed += compare("mov 0xc(%eax),%eax at 0x80200400", load, 3, state, 1u << EAX, ram - state.reg[EAX]);
    state.reg[EAX] = 0xA0000400u;
    failed += compare("mov 0xc(%eax),%eax at 0xa0000400", load, 3, state, 1u << EAX, ram - state.reg[EAX]);
#ifndef _WIN32
    state.reg[EAX] = 0x00600400u;
    failed += compare("mov 0xc(%eax),%eax at 0x00600400", load, 3, state, 1u << EAX, ram - state.reg[EAX]);
#endif
    state.reg[EAX] = LOW;
    failed += compare("mov %ecx,0xc(%eax) at 0x400", store, 3, state, 1u << EAX, 0x80000000u);

#ifndef __x86_64__
    *(uint32_t*)(RAM + LOW + 8) = (uint32_t)(uintptr_t)called;
    failed += compare("call *0x8(%eax)", call, 3, state, 1u << EAX, 0x80000000u);
    *(uint32_t*)(RAM + LOW + 8) = (uint32_t)(uintptr_t)jumped;
    failed += compare("jmp *0x8(%eax)", jmp, 3, state, 1u << EAX, 0x80000000u);
#endif

    state.reg[ESI] = LOW;
    state.reg[EDI] = 0x80000800u;
    state.reg[ECX] = 5;
    failed += compare("rep movsl from a mirror", rep_movsl, 2, state, 1u << ESI, 0x80000000u);
#ifdef __x86_64__
    failed += compare("rep movsq from a mirror", rep_movsq, 3, state, 1u << ESI, 0x80000000u);
#endif
    failed += compare("movsb from a mirror", movsb, 1, state, 1u << ESI, 0x80000000u);
    failed += compare("lodsl from a mirror", lodsl, 1, state, 1u << ESI, 0x80000000u);
    state.reg[EDI] = LOW;
    state.reg[ESI] = (uintptr_t)buffer;
    failed += compare("rep stosl into a mirror", rep_stosl, 2, state, 1u << EDI, 0x80000000u);
#ifdef __x86_64__
    /* It uses the low half of rcx and rdi alone. */
    state.reg[ECX] |= (uintptr_t)0x12345678 << 32;
    state.reg[EDI] |= (uintptr_t)0x12345678 << 32;
    failed += compare("addr32 rep stosq into a mirror", addr32_rep_stosq, 4, state, 1u << EDI, 0x80000000u);
#endif
    return failed;
}

/* Goes deeper until it passes the end of its stack, which never stops it. */
static volatile int never = -1;

static int deeper(int depth) {
    volatile char frame[1024];
    frame[0] = (char)depth;
    return depth == never ? 0 : deeper(depth + 1) + frame[0];
}

static void PORT_GAME_CALL overflow(void) {
    deeper(0);
}

static int start_overflow(void) {
    port_thread_switch(port_thread_new((void (*)(void))overflow));
    return 0;
}

int main(int argc, char** argv) {
    int i, failed, tested, skipped = 0;
    uint32_t places[1];
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!port_memory_init()) {
        return 1;
    }
#if defined(_WIN32) && defined(__x86_64__)
    /* Where the jmp to run_back reaches. */
    for (i = 0; !code && i < 0x1000; i++) {
        code = VirtualAlloc(
            (void*)(0x30000000 + (uintptr_t)i * 0x10000), 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    }
#elif defined(_WIN32)
    code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#else
#    ifdef __x86_64__
    i = MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT; /* where the jmp to run_back reaches */
#    else
    i = MAP_PRIVATE | MAP_ANONYMOUS;
#    endif
    code = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, i, -1, 0);
    if (code == MAP_FAILED) {
        code = NULL;
    }
#endif
    if (!code) {
        printf("memory test: no page for the code\n");
        return 1;
    }
    port_memory_add_game_code(code, code + 4096);
    if (argc > 1 && strcmp(argv[1], "outside") == 0) {
        volatile uint32_t* volatile null_field = (uint32_t*)(uintptr_t)0x10;
        printf("memory test: reading address 0x10 outside the game's code\n");
        return (int)*null_field;
    }
    if (argc > 1 && strcmp(argv[1], "stack") == 0) {
        printf("memory test: a thread of the game's code goes past the end of its stack\n");
        return port_thread_run_main(start_overflow);
    }
    if (argc > 1 && strcmp(argv[1], "ram") == 0) {
        void (*volatile in_ram)(void) = (void (*)(void))(uintptr_t)0x80010000u;
        printf("memory test: calling 0x80010000 in the PS1's RAM\n");
        in_ram();
        return 0;
    }
    for (i = 0; i < WINDOW; i++) {
        RAM[i] = (uint8_t)next_random();
    }
    failed = test_forms(&skipped);
    tested = compared;
    failed += test_others();
    printf("memory test: %d forms of the game's code (%d skipped) and %d other accesses, %d mismatched (places "
           "reported: %d)\n",
        tested, skipped, compared - tested, failed, port_memory_reported(places, 0));
    return failed != 0;
}
