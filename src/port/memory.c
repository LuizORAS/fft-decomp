/* The PS1's memory in the port. The game's code and data hold PS1 addresses,
 * so the port keeps the RAM's 2 MiB at 0x80000000 and the scratchpad's 1 KiB
 * at 0x1F800000, their own addresses, in a 32-bit program and in a 64-bit
 * one, whose game code has 4-byte pointers (CMakeLists.txt).
 *
 * On the PS1 the RAM also answers at its mirrors: below 0x00800000, from
 * 0x80200000 to 0x80800000 and from 0xA0000000 to 0xA0800000. The game reads
 * its kernel area, the RAM's first 64 KiB, through null pointers (QUIRKS.md).
 * The places known to do it have their fix under PORT (port_ram_if_null for a
 * value they take); for any other, a mirror faults here, and a fault in the
 * game's code is done again on the RAM, each place reported once. The
 * instruction runs again from a trampoline, with its memory operand made the
 * RAM's absolute address, so its result and flags are the CPU's own; a string
 * instruction is done here, one element at a time.
 *
 * Below 64 KiB neither system lets a program map memory (Linux with its usual
 * vm.mmap_min_addr), so there every access faults. The
 * mirrors past the RAM are reserved, and on Linux the low 8 MiB from 64 KiB
 * on as well; Windows keeps its own memory there (a 32-bit program itself at
 * 0x00400000), so there a mirror past 64 KiB may read the host's memory.
 *
 * The 8 MiB after the mirrors hold the stacks of the game's code, which
 * threads.c maps there; what lies between them faults, and the handler
 * reports a stack that overflows. On Linux it runs on a stack of its own for
 * that. */
#ifndef _WIN32
#    define _GNU_SOURCE
#endif
#include "memory.h"
#include "fft/port.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#    include <windows.h>
#else
#    include <signal.h>
#    include <sys/mman.h>
#    include <ucontext.h>
#    include <unistd.h>
#endif

#if !defined(__i386__) && !defined(__x86_64__)
#    error "memory.c decodes x86 instructions only"
#endif

#define SCRATCHPAD_ADDR 0x1F800000u
#define PAGE_BYTES      0x1000u
/* The addresses below which neither system maps memory. */
#define LOW_UNMAPPED 0x10000u

/* The general registers in the order x86 encodes them; r8 to r15 follow on
 * x86-64. */
#ifdef __x86_64__
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI, REGISTERS = 16 };
#else
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI, REGISTERS };
#endif

/* The registers of a faulting thread. */
typedef struct fault_cpu {
    uintptr_t reg[REGISTERS];
    uintptr_t ip;
} fault_cpu_t;

/* The game's code, whose faults the handler takes: a fault elsewhere (a
 * driver's, or the system's own) is not the game's. */
static struct {
    uintptr_t start, end;
} game_code[8];
static int game_code_count;

/* The places reported. The game runs one thread at a time, as on the PS1. */
static uint32_t reported[256];
static int reported_count;

/* Writes text to the error output; the fault handler calls it, so it uses
 * neither stdio nor the heap. */
static void say(const char* text) {
#ifdef _WIN32
    DWORD written;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, (DWORD)strlen(text), &written, NULL);
#else
    ssize_t ignored = write(2, text, strlen(text));
    (void)ignored;
#endif
}

static char* hex(char* out, uintptr_t value) {
    int shift;
    *out++ = '0';
    *out++ = 'x';
    for (shift = value > 0xFFFFFFFFu ? 60 : 28; shift >= 0; shift -= 4) {
        *out++ = "0123456789abcdef"[(value >> shift) & 15];
    }
    return out;
}

/* Says "port: TEXT at 0xWHERE (address 0xADDR)". */
static void report(const char* text, uintptr_t where, uintptr_t addr) {
    char line[160], *p = line;
    size_t n = strlen(text);
    memcpy(p, "port: ", 6);
    p += 6;
    memcpy(p, text, n);
    p += n;
    memcpy(p, " at ", 4);
    p = hex(p + 4, where);
    memcpy(p, " (address ", 10);
    p = hex(p + 10, addr);
    *p++ = ')';
    *p++ = '\n';
    *p = 0;
    say(line);
}

/* Reports a fault the handler cannot do again and stops the program. */
static void stop(const char* text, uintptr_t where, uintptr_t addr) {
    report(text, where, addr);
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 3);
#endif
    _exit(3);
}

int port_memory_is_game_code(uintptr_t ip) {
    int i;
    for (i = 0; i < game_code_count; i++) {
        if (ip >= game_code[i].start && ip < game_code[i].end) {
            return 1;
        }
    }
    return 0;
}

/* A jump into the PS1's RAM or the mirrors past it, which is never
 * executable: a function address the port has no function for, such as a
 * data word that names a function without a body in the port yet (the
 * loader leaves the disc's address there and counts it in its report). */
#define RAM_JUMP "a jump into the PS1's RAM, whose code the port never runs"

static int in_ps1_ram(uintptr_t ip) {
    return ip - RAM_ADDR < 0x00800000u;
}

/* An access to the stacks' addresses that faults: past the end of the stack
 * a thread of the game's code runs on, where threads.c leaves a page no
 * stack holds. */
#define STACK_PASSED "an access past the end of a stack of the game's code"

static int in_stacks(uintptr_t addr) {
    return addr - STACKS_ADDR < STACKS_END - STACKS_ADDR;
}

/* The RAM address a mirror of the RAM stands for, or 0. */
static uint32_t ram_mirror(uintptr_t addr) {
    if (addr < 0x00800000u || (addr >= 0x80200000u && addr < 0x80800000u)
        || (addr >= 0xA0000000u && addr < 0xA0800000u)) {
        return RAM_ADDR | ((uint32_t)addr & (RAM_BYTES - 1));
    }
    return 0;
}

/* The address the port holds addr at: the RAM for a mirror, else addr. */
static uintptr_t host_addr(uintptr_t addr) {
    uint32_t mirror = ram_mirror(addr);
    return mirror ? mirror : addr;
}

/* Whether an opcode takes a ModRM byte, in the one-byte map or after 0F. */
static int has_modrm(int two_byte, uint8_t op) {
    if (!two_byte) {
        if (op < 0x40) {
            return (op & 7) < 4;
        }
        return op == 0x62 || op == 0x63 || op == 0x69 || op == 0x6B || (op >= 0x80 && op <= 0x8F) || op == 0xC0
            || op == 0xC1 || (op >= 0xC4 && op <= 0xC7) || (op >= 0xD0 && op <= 0xD3) || (op >= 0xD8 && op <= 0xDF)
            || op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF;
    }
    return op <= 0x03 || op == 0x0D || (op >= 0x10 && op <= 0x1F) || (op >= 0x28 && op <= 0x2F)
        || (op >= 0x40 && op <= 0x4F) || (op >= 0x50 && op <= 0x7F && op != 0x77) || (op >= 0x90 && op <= 0x9F)
        || op == 0xA3 || op == 0xA4 || op == 0xA5 || (op >= 0xAB && op <= 0xAF) || (op >= 0xB0 && op <= 0xB7)
        || (op >= 0xBA && op <= 0xC7) || op >= 0xD0;
}

/* The bytes of the immediate that follows the memory operand. */
static int immediate_bytes(int two_byte, uint8_t op, int reg, int operand16) {
    int full = operand16 ? 2 : 4;
    if (two_byte) {
        return (op >= 0x70 && op <= 0x73) || op == 0xA4 || op == 0xAC || op == 0xBA || op == 0xC2
            || (op >= 0xC4 && op <= 0xC6);
    }
    switch (op) {
    case 0x6B:
    case 0x80:
    case 0x82:
    case 0x83:
    case 0xC0:
    case 0xC1:
    case 0xC6:
        return 1;
    case 0x69:
    case 0x81:
    case 0xC7:
        return full;
    case 0xF6:
        return reg < 2 ? 1 : 0;
    case 0xF7:
        return reg < 2 ? full : 0;
    }
    return 0;
}

/* The page a thread runs a rewritten instruction from, one per thread, where
 * a jump of 32 bits reaches the game's code: on x86-64 in the low 2 GiB. */
static uint8_t* trampoline(void) {
#ifdef _WIN32
    static DWORD slot = TLS_OUT_OF_INDEXES;
    uint8_t* page;
    if (slot == TLS_OUT_OF_INDEXES) {
        slot = TlsAlloc();
    }
    page = TlsGetValue(slot);
    if (!page) {
#    ifdef __x86_64__
        /* The first free place past the program. */
        uintptr_t at = 0x30000000u;
        for (; !page && at < RAM_ADDR; at += 0x10000) {
            page = VirtualAlloc((void*)at, PAGE_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        }
#    else
        page = VirtualAlloc(NULL, PAGE_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#    endif
        TlsSetValue(slot, page);
    }
    return page;
#else
    static __thread uint8_t* page;
    if (!page) {
#    ifdef __x86_64__
        int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT;
#    else
        int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#    endif
        void* p = mmap(NULL, PAGE_BYTES, PROT_READ | PROT_WRITE | PROT_EXEC, flags, -1, 0);
        page = p == MAP_FAILED ? NULL : p;
    }
    return page;
#endif
}

/* Does one element of movs, stos or lods, of size bytes, whose operands are
 * esi and edi; the instruction runs again for the next one while a rep
 * counts. mask has the bits of esi, edi and the count that it uses. The
 * direction flag is clear, as the ABI keeps it. */
static int redo_string(fault_cpu_t* cpu, const uint8_t* next, uint8_t op, int size, int rep, uintptr_t mask) {
    int reads = op != 0xAA && op != 0xAB, writes = op != 0xAC && op != 0xAD;
    uintptr_t source = cpu->reg[ESI] & mask, target = cpu->reg[EDI] & mask;
    uintptr_t from = host_addr(source), to = host_addr(target), value = cpu->reg[EAX];
    if (!(reads && from != source) && !(writes && to != target)) {
        return 0;
    }
    if (reads) {
        /* On x86-64, 4 bytes into eax clear the upper half of rax. */
        value = size == 4 ? 0 : value;
        memcpy(&value, (void*)from, size);
        cpu->reg[ESI] = (source + size) & mask;
    }
    if (writes) {
        memcpy((void*)to, &value, size);
        cpu->reg[EDI] = (target + size) & mask;
    } else {
        cpu->reg[EAX] = value;
    }
    if (rep) {
        cpu->reg[ECX] = (cpu->reg[ECX] - 1) & mask;
    }
    if (!rep || cpu->reg[ECX] == 0) {
        cpu->ip = (uintptr_t)next;
    }
    return 1;
}

/* Does the faulting instruction again on the RAM; 1 when the thread goes on
 * from cpu->ip. */
static int redo(fault_cpu_t* cpu) {
    const uint8_t *start = (const uint8_t*)cpu->ip, *p = start, *opcode, *after;
    int operand16 = 0, rep = 0, two_byte = 0, address32 = 0, rex = 0;
    int mod, reg, rm, base = -1, index = -1, scale = 1, immediate, n = 0;
    int32_t disp = 0, back;
    uintptr_t ea;
    uint32_t mirror;
    uint8_t op, *t;

    for (;; p++) {
        if (*p == 0x66) {
            operand16 = 1;
        } else if (*p == 0xF2 || *p == 0xF3) {
            rep = 1;
#ifdef __x86_64__
        } else if (*p == 0x67) {
            address32 = 1;
#endif
        } else if (*p != 0x26 && *p != 0x2E && *p != 0x36 && *p != 0x3E && *p != 0xF0) {
            break;
        }
    }
    /* An fs/gs override, or a 16-bit address: none in the game's code. */
    if (*p == 0x67 || *p == 0x64 || *p == 0x65) {
        return 0;
    }
    opcode = p;
#ifdef __x86_64__
    if ((*p & 0xF0) == 0x40) {
        rex = *p++;
    }
#endif
    op = *p++;
    if (op == 0x0F) {
        two_byte = 1;
        op = *p++;
        if (op == 0x38 || op == 0x3A) {
            return 0;
        }
    }
    if (!two_byte && (op == 0xA4 || op == 0xA5 || op == 0xAA || op == 0xAB || op == 0xAC || op == 0xAD)) {
        int size = !(op & 1) ? 1 : (rex & 8) ? 8 : operand16 ? 2 : 4;
        return redo_string(cpu, p, op, size, rep, address32 ? 0xFFFFFFFFu : UINTPTR_MAX);
    }
    if (!has_modrm(two_byte, op)) {
        return 0;
    }
    mod = *p >> 6;
    reg = (*p >> 3) & 7;
    rm = *p++ & 7;
    if (mod == 3) {
        return 0;
    }
    if (rm == 4) {
        scale = 1 << (*p >> 6);
        index = ((*p >> 3) & 7) | (rex & 2) << 2;
        base = *p++ & 7;
        if (index == ESP) {
            index = -1;
        }
        if (base == EBP && mod == 0) {
            base = -1;
            mod = 2;
        }
    } else if (rm == 5 && mod == 0) {
#ifdef __x86_64__
        /* From the instruction: a global's address, never a mirror's. */
        return 0;
#else
        mod = 2;
#endif
    } else {
        base = rm;
    }
    if (base >= 0) {
        base |= (rex & 1) << 3;
    }
    if (mod == 1) {
        disp = (int8_t)*p++;
    } else if (mod == 2) {
        memcpy(&disp, p, 4);
        p += 4;
    }
    ea = (base >= 0 ? cpu->reg[base] : 0) + (index >= 0 ? cpu->reg[index] * scale : 0) + (uintptr_t)(intptr_t)disp;
    mirror = ram_mirror(address32 ? (uint32_t)ea : ea);
    if (!mirror) {
        return 0;
    }
    immediate = immediate_bytes(two_byte, op, reg, operand16);
    after = p + immediate;
    t = trampoline();
    if (!t) {
        return 0;
    }
#ifdef __x86_64__
    /* A call or jmp through 8 bytes, where the game's pointers have 4: none
     * in its code. */
    if (!two_byte && op == 0xFF && reg >= 2 && reg <= 5) {
        return 0;
    }
    /* The prefixes, a 32-bit address, the opcode and a ModRM of the same reg
     * with an absolute address (which a SIB byte says here, as the ModRM
     * alone is relative to the instruction). */
    for (; start < opcode; start++) {
        if (*start != 0x67) {
            t[n++] = *start;
        }
    }
    t[n++] = 0x67;
    if (rex) {
        t[n++] = (uint8_t)(rex & ~3);
    }
    if (two_byte) {
        t[n++] = 0x0F;
    }
    t[n++] = op;
    t[n++] = (uint8_t)((reg << 3) | 4);
    t[n++] = 0x25;
#else
    if (!two_byte && op == 0xFF && reg == 2) {
        /* call through a pointer in a mirror: push the return address, then
         * jmp *mirror. */
        t[0] = 0x68;
        memcpy(t + 1, &after, 4);
        t[5] = 0xFF;
        t[6] = 0x25;
        memcpy(t + 7, &mirror, 4);
        cpu->ip = (uintptr_t)t;
        return 1;
    }
    /* The prefixes and opcode and a ModRM of the same reg with an absolute
     * address. */
    n = (int)(opcode - start) + (two_byte ? 2 : 1);
    memcpy(t, start, n);
    t[n++] = (uint8_t)((reg << 3) | 5);
#endif
    /* Then the address, the immediate and a jmp back. */
    memcpy(t + n, &mirror, 4);
    n += 4;
    memcpy(t + n, p, immediate);
    n += immediate;
    back = (int32_t)(after - (t + n + 5));
    t[n] = 0xE9;
    memcpy(t + n + 1, &back, 4);
    cpu->ip = (uintptr_t)t;
    return 1;
}

/* Takes a fault at addr: 1 when the game's code goes on. */
static int handle(fault_cpu_t* cpu, uintptr_t addr) {
    uintptr_t ip = cpu->ip;
    int i;
    if (!port_memory_is_game_code(ip) || !redo(cpu)) {
        return 0;
    }
    for (i = 0; i < reported_count; i++) {
        if (reported[i] == ip) {
            return 1;
        }
    }
    if (reported_count < (int)(sizeof reported / sizeof reported[0])) {
        reported[reported_count++] = (uint32_t)ip;
    }
    report("a memory access to a RAM mirror done on the PS1 RAM", ip, addr);
    return 1;
}

#ifdef _WIN32
/* Where a stack of the game's code was passed, and the stack this handler
 * reports it on: the system leaves it less than a page of the one passed. */
static uintptr_t passed_where, passed_addr;
static char handler_stack[0x10000] __attribute__((aligned(16)));

#    ifdef _WIN64
#        define CONTEXT_IP Rip
#        define CONTEXT_SP Rsp
/* The thread environment block's field for the lowest address of the stack's
 * reservation. */
#        define STACK_RESERVATION 0x1478
#    else
#        define CONTEXT_IP        Eip
#        define CONTEXT_SP        Esp
#        define STACK_RESERVATION 0xE0C
#    endif

static void __attribute__((noreturn, noinline)) report_stack_passed(void) {
    NT_TIB* tib = (NT_TIB*)NtCurrentTeb();
    tib->StackBase = handler_stack + sizeof handler_stack;
    tib->StackLimit = handler_stack;
    *(void**)((char*)tib + STACK_RESERVATION) = handler_stack;
    stop(STACK_PASSED, passed_where, passed_addr);
}

static LONG WINAPI last_chance(EXCEPTION_POINTERS* info);

/* A vectored handler, called for every exception before the frame handlers:
 * one outside the game's code goes on to the next. */
static LONG CALLBACK fault(EXCEPTION_POINTERS* info) {
    CONTEXT* c = info->ContextRecord;
    EXCEPTION_RECORD* e = info->ExceptionRecord;
    fault_cpu_t cpu;
    uintptr_t addr = e->NumberParameters >= 2 ? e->ExceptionInformation[1] : 0;
    /* The system raises a stack overflow at a stack's guard page
     * (threads.c), and leaves this handler what remains of that page. */
    if ((e->ExceptionCode == EXCEPTION_STACK_OVERFLOW && in_stacks(c->CONTEXT_SP))
        || ((e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || e->ExceptionCode == EXCEPTION_GUARD_PAGE)
            && e->NumberParameters >= 2 && in_stacks(addr))) {
        passed_where = c->CONTEXT_IP;
        passed_addr = e->NumberParameters >= 2 ? addr : c->CONTEXT_SP;
#    ifdef _WIN64
        __asm__ volatile("movq %0, %%rsp\n\tcall *%1"
            :
            : "r"(handler_stack + sizeof handler_stack - 64), "r"(report_stack_passed)
            : "memory");
#    else
        __asm__ volatile("movl %0, %%esp\n\tcall *%1"
            :
            : "r"(handler_stack + sizeof handler_stack - 16), "r"(report_stack_passed)
            : "memory");
#    endif
    }
    if (e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && in_ps1_ram(c->CONTEXT_IP)) {
        stop(RAM_JUMP, c->CONTEXT_IP, addr);
    }
    if (e->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || e->NumberParameters < 2
        || !port_memory_is_game_code(c->CONTEXT_IP)) {
        /* On a stack of the game's code the system finds no way back to
         * last_chance, and would end the program without running it: on
         * 32-bit Windows with no frame handler in the stack's chain
         * (threads.c), on 64-bit Windows since the game's code has no table
         * that says how to leave it. */
#    ifdef _WIN64
        if (in_stacks(c->CONTEXT_SP) && e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
#    else
        if (in_stacks(c->CONTEXT_SP) && ((NT_TIB*)NtCurrentTeb())->ExceptionList == (void*)-1) {
#    endif
            return last_chance(info);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
#    ifdef _WIN64
    /* The context has them in the order x86-64 encodes them. */
    memcpy(cpu.reg, &c->Rax, sizeof cpu.reg);
#    else
    cpu.reg[EAX] = c->Eax;
    cpu.reg[ECX] = c->Ecx;
    cpu.reg[EDX] = c->Edx;
    cpu.reg[EBX] = c->Ebx;
    cpu.reg[ESP] = c->Esp;
    cpu.reg[EBP] = c->Ebp;
    cpu.reg[ESI] = c->Esi;
    cpu.reg[EDI] = c->Edi;
#    endif
    cpu.ip = c->CONTEXT_IP;
    /* ExceptionInformation[0] is 8 for a fault on executing addr. */
    if (e->ExceptionInformation[0] == 8 || !handle(&cpu, addr)) {
        stop("a memory fault in the game's code", c->CONTEXT_IP, addr);
    }
#    ifdef _WIN64
    memcpy(&c->Rax, cpu.reg, sizeof cpu.reg);
#    else
    c->Eax = cpu.reg[EAX];
    c->Ecx = cpu.reg[ECX];
    c->Edx = cpu.reg[EDX];
    c->Ebx = cpu.reg[EBX];
    c->Esp = cpu.reg[ESP];
    c->Ebp = cpu.reg[EBP];
    c->Esi = cpu.reg[ESI];
    c->Edi = cpu.reg[EDI];
#    endif
    c->CONTEXT_IP = cpu.ip;
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* An exception nothing handled: report it and stop. */
static LONG WINAPI last_chance(EXCEPTION_POINTERS* info) {
    EXCEPTION_RECORD* e = info->ExceptionRecord;
    stop(e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ? "a memory fault" : "an exception",
        info->ContextRecord->CONTEXT_IP, e->NumberParameters >= 2 ? e->ExceptionInformation[1] : 0);
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
/* SIGSEGV: done again in the game's code, else reported and stopped. */
static void fault(int sig, siginfo_t* info, void* context) {
#    ifdef __x86_64__
    static const int map[REGISTERS] = { REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI, REG_R8,
        REG_R9, REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15 };
    enum { IP = REG_RIP };
#    else
    static const int map[REGISTERS] = { REG_EAX, REG_ECX, REG_EDX, REG_EBX, REG_ESP, REG_EBP, REG_ESI, REG_EDI };
    enum { IP = REG_EIP };
#    endif
    greg_t* g = ((ucontext_t*)context)->uc_mcontext.gregs;
    uintptr_t addr = (uintptr_t)info->si_addr;
    fault_cpu_t cpu;
    int i;
    (void)sig;
    for (i = 0; i < REGISTERS; i++) {
        cpu.reg[i] = (uintptr_t)g[map[i]];
    }
    cpu.ip = (uintptr_t)g[IP];
    if (in_stacks(addr)) {
        stop(STACK_PASSED, cpu.ip, addr);
    }
    if (in_ps1_ram(cpu.ip)) {
        stop(RAM_JUMP, cpu.ip, addr);
    }
    if (!handle(&cpu, addr)) {
        stop(port_memory_is_game_code(cpu.ip) ? "a memory fault in the game's code" : "a memory fault", cpu.ip, addr);
    }
    for (i = 0; i < REGISTERS; i++) {
        g[map[i]] = (greg_t)cpu.reg[i];
    }
    g[IP] = (greg_t)cpu.ip;
}
#endif

void port_memory_add_game_code(const void* start, const void* end) {
    if (game_code_count < (int)(sizeof game_code / sizeof game_code[0])) {
        game_code[game_code_count].start = (uintptr_t)start;
        game_code[game_code_count].end = (uintptr_t)end;
        game_code_count++;
    }
}

/* Maps bytes at addr, readable and writable (or reserved, faulting, when not
 * usable); 0 when the system holds part of them. */
static int map(uint32_t addr, uint32_t bytes, int usable) {
#ifdef _WIN32
    return VirtualAlloc((void*)(uintptr_t)addr, bytes, usable ? MEM_RESERVE | MEM_COMMIT : MEM_RESERVE,
               usable ? PAGE_READWRITE : PAGE_NOACCESS)
        == (void*)(uintptr_t)addr;
#else
    return mmap((void*)(uintptr_t)addr, bytes, usable ? PROT_READ | PROT_WRITE : PROT_NONE,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | (usable ? 0 : MAP_NORESERVE), -1, 0)
        == (void*)(uintptr_t)addr;
#endif
}

int port_memory_init(void) {
    static const struct {
        uint32_t addr, end;
    } mirrors[] = {
#ifndef _WIN32
        { LOW_UNMAPPED, 0x00800000u },
#endif
        { RAM_ADDR + RAM_BYTES, 0x80800000u },
        { 0xA0000000u, 0xA0800000u },
    };
    int i;
    if (!map(RAM_ADDR, RAM_BYTES, 1)) {
        report("the PS1 RAM cannot be mapped", RAM_ADDR, RAM_BYTES);
        return 0;
    }
    if (!map(SCRATCHPAD_ADDR, PAGE_BYTES, 1)) {
        report("the scratchpad cannot be mapped", SCRATCHPAD_ADDR, PAGE_BYTES);
        return 0;
    }
    /* A mirror the system already holds reads its memory, not the RAM. */
    for (i = 0; i < (int)(sizeof mirrors / sizeof mirrors[0]); i++) {
        if (!map(mirrors[i].addr, mirrors[i].end - mirrors[i].addr, 0)) {
            report("a RAM mirror cannot be reserved", mirrors[i].addr, mirrors[i].end);
        }
    }
    if (!map(STACKS_ADDR, STACKS_END - STACKS_ADDR, 0)) {
        report("the stacks of the game's code cannot be reserved", STACKS_ADDR, STACKS_END);
        return 0;
    }
#ifdef _WIN32
    AddVectoredExceptionHandler(1, fault);
    SetUnhandledExceptionFilter(last_chance);
#else
    {
        /* The handler's own stack, where it reports a stack that overflows. */
        static char handler_stack[0x10000];
        stack_t own;
        struct sigaction action;
        own.ss_sp = handler_stack;
        own.ss_size = sizeof handler_stack;
        own.ss_flags = 0;
        sigaltstack(&own, NULL);
        memset(&action, 0, sizeof action);
        action.sa_sigaction = fault;
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigaction(SIGSEGV, &action, NULL);
    }
#endif
    return 1;
}

void* port_ram_if_null(const void* pointer) {
    return pointer != NULL ? (void*)pointer : (void*)(uintptr_t)RAM_ADDR;
}

int port_memory_reported(uint32_t* places, int max) {
    int i;
    for (i = 0; i < reported_count && i < max; i++) {
        places[i] = reported[i];
    }
    return reported_count;
}

int port_memory_write_code(void* at, const void* bytes, uint32_t size) {
    uintptr_t first = (uintptr_t)at & ~(uintptr_t)(PAGE_BYTES - 1);
    uintptr_t length = (uintptr_t)at + size - first;
#ifdef _WIN32
    DWORD old;
    if (!VirtualProtect((void*)first, length, PAGE_EXECUTE_READWRITE, &old)) {
        return 0;
    }
    memcpy(at, bytes, size);
    VirtualProtect((void*)first, length, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, size);
#else
    if (mprotect((void*)first, length, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        return 0;
    }
    memcpy(at, bytes, size);
    mprotect((void*)first, length, PROT_READ | PROT_EXEC);
#endif
    return 1;
}
