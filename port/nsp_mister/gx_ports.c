// dos-mister: the 3D engine's command ports for the game's own ARM code (docs/native-port-plan.md, M5).
//
// On the DS every store to 0x04000400-0x040005ff is a geometry command, so the host has to see each one, in order.
// NitroSDK-PC's layer reaches them through HW_REG; the game's ARM code stores to them directly. The module moves the
// ports' addresses in the code's literal pools up by DOS_GX_ALIAS (port/dos_module/dos_boot.c), to memory that is
// never accessible. The first time an instruction reaches the alias it faults, and is replaced by a branch to a stub
// of its own, which carries the access out through the host's registers. It faults once; from then on it is a call.
//
// The timers, VRAM banks, divider and square root are reached the same way: their accesses act at once too.
//
// The stubs are kept by address and instruction, so an overlay loaded again finds the ones it had.
#include "gx_ports.h"

#if defined(__arm__)
#include <stdio.h>
#include <sys/mman.h>
#include <ucontext.h>

void *pc_reg_storage(uintptr_t addr);
void pc_gpu3d_flush(void);
void pc_gpu3d_port_write(uintptr_t addr, uint32_t word);
void pc_dma_run_pending(void);
void pc_vram_sync(void);
void pc_timer_note_write(uintptr_t addr);

#define ALIAS_FIRST (0x04000000u + DOS_GX_ALIAS)
#define ALIAS_END (ALIAS_FIRST + 0x1000u)
// The upper part of the jump page (nsp_mister.c); the module's own slots are below it
#define STUBS 0x01ff2000u
#define STUBS_END 0x01ff8000u
#define STUB_WORDS 6u
#define SITES ((STUBS_END - STUBS) / (STUB_WORDS * 4u))
#define HASH 4096u

typedef struct Site {
    uint32_t pc;
    uint32_t instruction;
} Site;

static Site sSites[SITES];
static uint32_t sSiteCount;
static uint16_t sHash[HASH]; // site number + 1

__attribute__((constructor)) static void MapAlias(void) {
    void *want = (void *)(uintptr_t)ALIAS_FIRST;
    if (mmap(want, 0x1000, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != want) {
        fprintf(stderr, "dos-mister: keeping the 3D ports' alias at %p free failed\n", want);
    }
}

static uint32_t Load(uint32_t address, int size) {
    if (address - ALIAS_FIRST >= ALIAS_END - ALIAS_FIRST) {
        return size == 4 ? *(volatile uint32_t *)address : size == 2 ? *(volatile uint16_t *)address
                                                                     : *(volatile uint8_t *)address;
    }
    volatile uint8_t *from = pc_reg_storage((address & ~3u) - DOS_GX_ALIAS);
    from += address & 3u;
    return size == 4 ? *(volatile uint32_t *)from : size == 2 ? *(volatile uint16_t *)from : *from;
}

static void Store(uint32_t address, uint32_t value, int size) {
    if (address - ALIAS_FIRST < ALIAS_END - ALIAS_FIRST) {
        uint32_t reg = address - DOS_GX_ALIAS;
        if (size == 4 && reg >= 0x04000400u && reg < 0x040005ccu) {
            pc_gpu3d_port_write(reg, value);
            return;
        }
        const bool vram = reg >= 0x04000240u && reg < 0x0400024au;
        if (vram) {
            // Stored and taken in at once, so VRAM needs no closing until the new banks are in place, as the storage
            // pc_reg_storage gives for these registers does. Another register's access brings the display to now
            pc_reg_storage(0x04000208u);
            if (size == 4) {
                *(volatile uint32_t *)(uintptr_t)reg = value;
            } else if (size == 2) {
                *(volatile uint16_t *)(uintptr_t)reg = (uint16_t)value;
            } else {
                *(volatile uint8_t *)(uintptr_t)reg = (uint8_t)value;
            }
            pc_vram_sync();
            return;
        }
        // The banks' registers and the divider's are plain storage, by byte
        address = (uint32_t)(uintptr_t)pc_reg_storage(reg);
        // A timer's storage holds its counter: the host is told that this is a write, so that a reload equal to the
        // counter is taken too
        if (reg >= 0x04000100u && reg < 0x04000110u) {
            pc_timer_note_write(reg);
        }
    }
    if (size == 4) {
        *(volatile uint32_t *)address = value;
    } else if (size == 2) {
        *(volatile uint16_t *)address = (uint16_t)value;
    } else {
        *(volatile uint8_t *)address = (uint8_t)value;
    }
    pc_gpu3d_flush();
}

// Whether Run can carry the instruction out: LDR/STR(B), LDRH/STRH/LDRSB/LDRSH, LDM/STM, without PC or a changed SP
static bool Known(uint32_t i) {
    uint32_t rn = (i >> 16) & 15, rd = (i >> 12) & 15;
    if ((i >> 28) == 15) {
        return false;
    }
    if ((i & 0x0e000000u) == 0x08000000u) {
        return !(i & 0x00400000u) && rn != 13 && rn != 15 && !(i & 0xa000u);
    }
    if (rn == 13 || rn == 15 || rd == 13 || rd == 15) {
        return false;
    }
    if ((i & 0x0c000000u) == 0x04000000u) {
        // A register offset only unshifted or shifted left
        return !(i & 0x02000000u) || (!(i & 0x70u) && (i & 15) != 13 && (i & 15) != 15);
    }
    // Halfwords and signed loads; bit 20 clear with the S bit is LDRD/STRD
    return (i & 0x0e000090u) == 0x00000090u && (i & 0x60u) && ((i & 0x00100000u) || (i & 0x60u) == 0x20u) &&
           ((i & 0x00400000u) || ((i & 15) != 13 && (i & 15) != 15));
}

// r: r0 to r12, then LR
static void Run(uint32_t i, uint32_t *r) {
#define REG(n) r[(n) == 14 ? 13 : (n)]
    uint32_t *base = &REG((i >> 16) & 15);
    bool pre = i & 0x01000000u, up = i & 0x00800000u, write = i & 0x00200000u, load = i & 0x00100000u;
    // A transfer to the FIFO that was started before this access comes before it
    pc_dma_run_pending();
    if ((i & 0x0e000000u) == 0x08000000u) {
        uint32_t count = (uint32_t)__builtin_popcount(i & 0xffffu), start = *base;
        uint32_t address = up ? start + (pre ? 4 : 0) : start - count * 4 + (pre ? 0 : 4);
        uint32_t end = up ? start + count * 4 : start - count * 4;
        bool baseLoaded = load && (i & (1u << ((i >> 16) & 15)));
        for (int n = 0; n < 15; n++) {
            if (i & (1u << n)) {
                if (load) {
                    REG(n) = Load(address, 4);
                } else {
                    Store(address, REG(n), 4);
                }
                address += 4;
            }
        }
        if (write && !baseLoaded) {
            *base = end;
        }
        return;
    }
    uint32_t *data = &REG((i >> 12) & 15);
    uint32_t offset;
    int size;
    bool sign = false;
    if ((i & 0x0c000000u) == 0x04000000u) {
        offset = (i & 0x02000000u) ? REG(i & 15) << ((i >> 7) & 31) : (i & 0xfffu);
        size = (i & 0x00400000u) ? 1 : 4;
    } else {
        offset = (i & 0x00400000u) ? (((i >> 4) & 0xf0u) | (i & 15u)) : REG(i & 15);
        size = (i & 0x20u) ? 2 : 1;
        sign = i & 0x40u;
    }
    uint32_t moved = up ? *base + offset : *base - offset, address = pre ? moved : *base;
    if (load) {
        uint32_t v = Load(address, size);
        if (!pre || write) {
            *base = moved;
        }
        *data = !sign ? v : size == 2 ? (uint32_t)(int32_t)(int16_t)v : (uint32_t)(int32_t)(int8_t)v;
    } else {
        Store(address, *data, size);
        if (!pre || write) {
            *base = moved;
        }
    }
#undef REG
}

// frame: r0 to r12, LR, and where to go on
__attribute__((used)) void dos_gx_port_access(const Site *site, uint32_t *frame) {
    const uint32_t i = site->instruction;
    frame[14] = site->pc + 4;
    // The usual store of a word to a command port, STR with an immediate offset
    if ((i & 0x0f700000u) == 0x05000000u) {
        const uint32_t base = (i >> 16) & 15, data = (i >> 12) & 15, offset = i & 0xfffu;
        const uint32_t from = frame[base == 14 ? 13 : base], reg = ((i & 0x00800000u) ? from + offset : from - offset) - DOS_GX_ALIAS;
        if (reg >= 0x04000400u && reg < 0x040005ccu) {
            pc_dma_run_pending();
            pc_gpu3d_port_write(reg, frame[data == 14 ? 13 : data]);
            return;
        }
    }
    Run(site->instruction, frame);
}

// From a stub, with its site in r0 and frame on the stack. The C runs on a stack aligned to 8, and the flags are kept
void dos_gx_port_common(void);
__asm__("    .text\n"
        "    .arm\n"
        "    .p2align 2\n"
        "    .type dos_gx_port_common, %function\n"
        "dos_gx_port_common:\n"
        "    mov r1, sp\n"
        "    mov r4, sp\n"
        "    mrs r5, cpsr\n"
        "    bic sp, sp, #7\n"
        "    bl dos_gx_port_access\n"
        "    msr cpsr_f, r5\n"
        "    mov sp, r4\n"
        "    pop {r0-r12, lr}\n"
        "    ldr pc, [sp], #4\n"
        "    .size dos_gx_port_common, . - dos_gx_port_common\n");

// The site for an instruction, made if new, or -1 when there is no room
static int FindSite(uint32_t pc, uint32_t instruction) {
    uint32_t h = ((pc >> 2) * 2654435761u ^ instruction) % HASH;
    while (sHash[h] != 0) {
        const Site *s = &sSites[sHash[h] - 1];
        if (s->pc == pc && s->instruction == instruction) {
            return sHash[h] - 1;
        }
        h = (h + 1) % HASH;
    }
    if (sSiteCount == SITES) {
        return -1;
    }
    uint32_t n = sSiteCount++;
    sSites[n] = (Site){pc, instruction};
    sHash[h] = (uint16_t)(n + 1);
    uint32_t *stub = (uint32_t *)(uintptr_t)(STUBS + n * STUB_WORDS * 4u);
    stub[0] = 0xe24dd004u; // sub sp, sp, #4
    stub[1] = 0xe92d5fffu; // push {r0-r12, lr}
    stub[2] = 0xe59f0000u; // ldr r0, [pc, #0]
    stub[3] = 0xe59ff000u; // ldr pc, [pc, #0]
    stub[4] = (uint32_t)(uintptr_t)&sSites[n];
    stub[5] = (uint32_t)(uintptr_t)dos_gx_port_common;
    __builtin___clear_cache((char *)stub, (char *)(stub + STUB_WORDS));
    return (int)n;
}

bool dos_gx_ports_fault(uintptr_t address, void *context) {
    mcontext_t *m = &((ucontext_t *)context)->uc_mcontext;
    uint32_t pc = m->arm_pc;
    if (address < ALIAS_FIRST || address >= ALIAS_END || (m->arm_cpsr & 0x20u)) {
        return false;
    }
    // Outside the game's code, a function of the module that was given the alias: carried out at each access, as its
    // code isn't changed
    const bool game = pc >= 0x01ff8000u && pc < 0x02400000u;
    volatile uint32_t *code = (volatile uint32_t *)(uintptr_t)pc;
    uint32_t instruction = *code;
    if (!Known(instruction)) {
        fprintf(stderr, "dos-mister: %08x at %08x reaches the 3D ports in a way not handled\n", instruction, pc);
        return false;
    }
    int n = game ? FindSite(pc, instruction) : -1;
    if (n < 0) {
        static bool reported;
        if (game && !reported) {
            reported = true;
            fprintf(stderr, "dos-mister: no room for more 3D port stubs; the rest fault each time\n");
        }
        uint32_t r[14] = {m->arm_r0, m->arm_r1, m->arm_r2, m->arm_r3, m->arm_r4, m->arm_r5, m->arm_r6,
                          m->arm_r7, m->arm_r8, m->arm_r9, m->arm_r10, m->arm_fp, m->arm_ip, m->arm_lr};
        Run(instruction, r);
        m->arm_r0 = r[0], m->arm_r1 = r[1], m->arm_r2 = r[2], m->arm_r3 = r[3], m->arm_r4 = r[4];
        m->arm_r5 = r[5], m->arm_r6 = r[6], m->arm_r7 = r[7], m->arm_r8 = r[8], m->arm_r9 = r[9];
        m->arm_r10 = r[10], m->arm_fp = r[11], m->arm_ip = r[12], m->arm_lr = r[13];
        m->arm_pc = pc + 4;
        return true;
    }
    // The branch keeps the instruction's condition, so the stub runs only when the instruction would have
    uint32_t stub = STUBS + (uint32_t)n * STUB_WORDS * 4u;
    *code = (instruction & 0xf0000000u) | 0x0a000000u | (((stub - pc - 8u) >> 2) & 0x00ffffffu);
    __builtin___clear_cache((char *)(uintptr_t)pc, (char *)(uintptr_t)(pc + 4u));
    return true;
}
#else
bool dos_gx_ports_fault(uintptr_t address, void *context) {
    (void)address;
    (void)context;
    return false;
}
#endif
