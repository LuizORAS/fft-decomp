/* The PS1's memory in the port. The game's code and data hold PS1 addresses,
 * so the port keeps the RAM's 2 MiB at 0x80000000 and the scratchpad's 1 KiB
 * at 0x1F800000, their own addresses, in a 32-bit program.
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
 * on as well; Windows keeps its own memory there (the program itself at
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

#ifndef __i386__
#    error "memory.c decodes 32-bit x86 instructions only"
#endif

#define SCRATCHPAD_ADDR 0x1F800000u
#define PAGE_BYTES      0x1000u
/* The addresses below which neither system maps memory. */
#define LOW_UNMAPPED 0x10000u

/* The general registers in the order x86 encodes them. */
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };

/* The registers of a faulting thread. */
typedef struct fault_cpu {
    uint32_t reg[8];
    uint32_t eip;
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

static char* hex(char* out, uint32_t value) {
    int shift;
    *out++ = '0';
    *out++ = 'x';
    for (shift = 28; shift >= 0; shift -= 4) {
        *out++ = "0123456789abcdef"[(value >> shift) & 15];
    }
    return out;
}

/* Says "port: TEXT at 0xWHERE (address 0xADDR)". */
static void report(const char* text, uint32_t where, uint32_t addr) {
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
static void stop(const char* text, uint32_t where, uint32_t addr) {
    report(text, where, addr);
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 3);
#endif
    _exit(3);
}

static int in_game_code(uint32_t eip) {
    int i;
    for (i = 0; i < game_code_count; i++) {
        if (eip >= game_code[i].start && eip < game_code[i].end) {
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

static int in_ps1_ram(uint32_t eip) {
    return eip - RAM_ADDR < 0x00800000u;
}

/* An access to the stacks' addresses that faults: past the end of the stack
 * a thread of the game's code runs on, where threads.c leaves a page no
 * stack holds. */
#define STACK_PASSED "an access past the end of a stack of the game's code"

static int in_stacks(uint32_t addr) {
    return addr - STACKS_ADDR < STACKS_END - STACKS_ADDR;
}

/* The RAM address a mirror of the RAM stands for, or 0. */
static uint32_t ram_mirror(uint32_t addr) {
    if (addr < 0x00800000u || (addr >= 0x80200000u && addr < 0x80800000u)
        || (addr >= 0xA0000000u && addr < 0xA0800000u)) {
        return RAM_ADDR | (addr & (RAM_BYTES - 1));
    }
    return 0;
}

/* The address the port holds addr at: the RAM for a mirror, else addr. */
static uint32_t host_addr(uint32_t addr) {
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

/* The page a thread runs a rewritten instruction from, one per thread. */
static uint8_t* trampoline(void) {
#ifdef _WIN32
    static DWORD slot = TLS_OUT_OF_INDEXES;
    uint8_t* page;
    if (slot == TLS_OUT_OF_INDEXES) {
        slot = TlsAlloc();
    }
    page = TlsGetValue(slot);
    if (!page) {
        page = VirtualAlloc(NULL, PAGE_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        TlsSetValue(slot, page);
    }
    return page;
#else
    static __thread uint8_t* page;
    if (!page) {
        void* p = mmap(NULL, PAGE_BYTES, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        page = p == MAP_FAILED ? NULL : p;
    }
    return page;
#endif
}

/* Does one element of movs, stos or lods, whose operands are esi and edi;
 * the instruction runs again for the next one while a rep counts. The
 * direction flag is clear, as the ABI keeps it. */
static int redo_string(fault_cpu_t* cpu, const uint8_t* next, uint8_t op, int operand16, int rep) {
    int size = (op & 1) ? (operand16 ? 2 : 4) : 1;
    int reads = op != 0xAA && op != 0xAB, writes = op != 0xAC && op != 0xAD;
    uint32_t from = host_addr(cpu->reg[ESI]), to = host_addr(cpu->reg[EDI]), value = cpu->reg[EAX];
    if (!(reads && from != cpu->reg[ESI]) && !(writes && to != cpu->reg[EDI])) {
        return 0;
    }
    if (reads) {
        memcpy(&value, (void*)(uintptr_t)from, size);
        cpu->reg[ESI] += size;
    }
    if (writes) {
        memcpy((void*)(uintptr_t)to, &value, size);
        cpu->reg[EDI] += size;
    } else {
        memcpy(&cpu->reg[EAX], &value, size);
    }
    if (!rep || --cpu->reg[ECX] == 0) {
        cpu->eip = (uint32_t)(uintptr_t)next;
    }
    return 1;
}

/* Does the faulting instruction again on the RAM; 1 when the thread goes on
 * from cpu->eip. */
static int redo(fault_cpu_t* cpu) {
    const uint8_t *start = (const uint8_t*)(uintptr_t)cpu->eip, *p = start, *opcode;
    int operand16 = 0, rep = 0, two_byte = 0;
    int mod, reg, rm, base = -1, index = -1, scale = 1, length, prefix, n;
    int32_t disp = 0, back;
    uint32_t ea, mirror, after;
    uint8_t op, *t;

    for (;; p++) {
        if (*p == 0x66) {
            operand16 = 1;
        } else if (*p == 0xF2 || *p == 0xF3) {
            rep = 1;
        } else if (*p != 0x26 && *p != 0x2E && *p != 0x36 && *p != 0x3E && *p != 0xF0) {
            break;
        }
    }
    /* An address-size or fs/gs override: none in the game's code. */
    if (*p == 0x67 || *p == 0x64 || *p == 0x65) {
        return 0;
    }
    opcode = p;
    op = *p++;
    if (op == 0x0F) {
        two_byte = 1;
        op = *p++;
        if (op == 0x38 || op == 0x3A) {
            return 0;
        }
    }
    if (!two_byte && (op == 0xA4 || op == 0xA5 || op == 0xAA || op == 0xAB || op == 0xAC || op == 0xAD)) {
        return redo_string(cpu, p, op, operand16, rep);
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
        index = (*p >> 3) & 7;
        base = *p++ & 7;
        if (index == ESP) {
            index = -1;
        }
        if (base == EBP && mod == 0) {
            base = -1;
            mod = 2;
        }
    } else if (rm == 5 && mod == 0) {
        mod = 2;
    } else {
        base = rm;
    }
    if (mod == 1) {
        disp = (int8_t)*p++;
    } else if (mod == 2) {
        memcpy(&disp, p, 4);
        p += 4;
    }
    ea = (base >= 0 ? cpu->reg[base] : 0) + (index >= 0 ? cpu->reg[index] * scale : 0) + (uint32_t)disp;
    mirror = ram_mirror(ea);
    if (!mirror) {
        return 0;
    }
    length = (int)(p - start) + immediate_bytes(two_byte, op, reg, operand16);
    after = cpu->eip + length;
    t = trampoline();
    if (!t) {
        return 0;
    }
    if (!two_byte && op == 0xFF && reg == 2) {
        /* call through a pointer in a mirror: push the return address, then
         * jmp *mirror. */
        t[0] = 0x68;
        memcpy(t + 1, &after, 4);
        t[5] = 0xFF;
        t[6] = 0x25;
        memcpy(t + 7, &mirror, 4);
    } else {
        /* The prefixes and opcode, a ModRM of the same reg with an absolute
         * address, the immediate, then jmp back. */
        prefix = (int)(opcode - start) + (two_byte ? 2 : 1);
        memcpy(t, start, prefix);
        n = prefix;
        t[n++] = (uint8_t)((reg << 3) | 5);
        memcpy(t + n, &mirror, 4);
        n += 4;
        memcpy(t + n, p, start + length - p);
        n += (int)(start + length - p);
        back = (int32_t)(after - ((uint32_t)(uintptr_t)t + n + 5));
        t[n] = 0xE9;
        memcpy(t + n + 1, &back, 4);
    }
    cpu->eip = (uint32_t)(uintptr_t)t;
    return 1;
}

/* Takes a fault at addr: 1 when the game's code goes on. */
static int handle(fault_cpu_t* cpu, uint32_t addr) {
    uint32_t eip = cpu->eip;
    int i;
    if (!in_game_code(eip) || !redo(cpu)) {
        return 0;
    }
    for (i = 0; i < reported_count; i++) {
        if (reported[i] == eip) {
            return 1;
        }
    }
    if (reported_count < (int)(sizeof reported / sizeof reported[0])) {
        reported[reported_count++] = eip;
    }
    report("a memory access to a RAM mirror done on the PS1 RAM", eip, addr);
    return 1;
}

#ifdef _WIN32
/* Where a stack of the game's code was passed, and the stack this handler
 * reports it on: the system leaves it less than a page of the one passed. */
static uint32_t passed_where, passed_addr;
static char handler_stack[0x10000];

static void __attribute__((noreturn, noinline)) report_stack_passed(void) {
    NT_TIB* tib = (NT_TIB*)NtCurrentTeb();
    tib->StackBase = handler_stack + sizeof handler_stack;
    tib->StackLimit = handler_stack;
    *(void**)((char*)tib + 0xE0C) = handler_stack; /* the lowest address of the stack's reservation */
    stop(STACK_PASSED, passed_where, passed_addr);
}

static LONG WINAPI last_chance(EXCEPTION_POINTERS* info);

/* A vectored handler, called for every exception before the frame handlers:
 * one outside the game's code goes on to the next. */
static LONG CALLBACK fault(EXCEPTION_POINTERS* info) {
    CONTEXT* c = info->ContextRecord;
    EXCEPTION_RECORD* e = info->ExceptionRecord;
    fault_cpu_t cpu;
    uint32_t addr;
    /* The system raises a stack overflow at a stack's guard page
     * (threads.c), and leaves this handler what remains of that page. */
    if ((e->ExceptionCode == EXCEPTION_STACK_OVERFLOW && in_stacks(c->Esp))
        || ((e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || e->ExceptionCode == EXCEPTION_GUARD_PAGE)
            && e->NumberParameters >= 2 && in_stacks((uint32_t)e->ExceptionInformation[1]))) {
        passed_where = c->Eip;
        passed_addr = e->NumberParameters >= 2 ? (uint32_t)e->ExceptionInformation[1] : c->Esp;
        __asm__ volatile("movl %0, %%esp\n\tcall *%1"
            :
            : "r"(handler_stack + sizeof handler_stack - 16), "r"(report_stack_passed)
            : "memory");
    }
    if (e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && in_ps1_ram(c->Eip)) {
        stop(RAM_JUMP, c->Eip, e->NumberParameters >= 2 ? (uint32_t)e->ExceptionInformation[1] : 0);
    }
    if (e->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || e->NumberParameters < 2 || !in_game_code(c->Eip)) {
        /* On a stack of the game's code with no frame handler in its chain
         * (threads.c), the system would end the program without running
         * last_chance. */
        if (in_stacks(c->Esp) && ((NT_TIB*)NtCurrentTeb())->ExceptionList == (void*)-1) {
            return last_chance(info);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    addr = (uint32_t)e->ExceptionInformation[1];
    cpu.reg[EAX] = c->Eax;
    cpu.reg[ECX] = c->Ecx;
    cpu.reg[EDX] = c->Edx;
    cpu.reg[EBX] = c->Ebx;
    cpu.reg[ESP] = c->Esp;
    cpu.reg[EBP] = c->Ebp;
    cpu.reg[ESI] = c->Esi;
    cpu.reg[EDI] = c->Edi;
    cpu.eip = c->Eip;
    /* ExceptionInformation[0] is 8 for a fault on executing addr. */
    if (e->ExceptionInformation[0] == 8 || !handle(&cpu, addr)) {
        stop("a memory fault in the game's code", c->Eip, addr);
    }
    c->Eax = cpu.reg[EAX];
    c->Ecx = cpu.reg[ECX];
    c->Edx = cpu.reg[EDX];
    c->Ebx = cpu.reg[EBX];
    c->Esp = cpu.reg[ESP];
    c->Ebp = cpu.reg[EBP];
    c->Esi = cpu.reg[ESI];
    c->Edi = cpu.reg[EDI];
    c->Eip = cpu.eip;
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* An exception nothing handled: report it and stop. */
static LONG WINAPI last_chance(EXCEPTION_POINTERS* info) {
    EXCEPTION_RECORD* e = info->ExceptionRecord;
    stop(e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ? "a memory fault" : "an exception",
        (uint32_t)info->ContextRecord->Eip, e->NumberParameters >= 2 ? (uint32_t)e->ExceptionInformation[1] : 0);
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
/* SIGSEGV: done again in the game's code, else reported and stopped. */
static void fault(int sig, siginfo_t* info, void* context) {
    static const int map[8] = { REG_EAX, REG_ECX, REG_EDX, REG_EBX, REG_ESP, REG_EBP, REG_ESI, REG_EDI };
    greg_t* g = ((ucontext_t*)context)->uc_mcontext.gregs;
    uint32_t addr = (uint32_t)(uintptr_t)info->si_addr;
    fault_cpu_t cpu;
    int i;
    (void)sig;
    for (i = 0; i < 8; i++) {
        cpu.reg[i] = (uint32_t)g[map[i]];
    }
    cpu.eip = (uint32_t)g[REG_EIP];
    if (in_stacks(addr)) {
        stop(STACK_PASSED, cpu.eip, addr);
    }
    if (in_ps1_ram(cpu.eip)) {
        stop(RAM_JUMP, cpu.eip, addr);
    }
    if (!handle(&cpu, addr)) {
        stop(in_game_code(cpu.eip) ? "a memory fault in the game's code" : "a memory fault", cpu.eip, addr);
    }
    for (i = 0; i < 8; i++) {
        g[map[i]] = (greg_t)cpu.reg[i];
    }
    g[REG_EIP] = (greg_t)cpu.eip;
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
