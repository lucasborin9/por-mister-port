// por-mister: the PoR module's start (DoS's docs/native-port-plan.md, M4; this repo's docs/native-port-plan.md).
//
// The game's own ARM code runs in place at its DS addresses, read from the player's ROM at start; NitroSDK-PC's SDK
// layer and the decompiled C in this module take over function by function. NitroMain here does what the DS's boot
// and the game's crt0 do before the game's main:
//   - the ARM9 binary from the ROM to main RAM (PoR's is not compressed), its autoloads (ITCM, DTCM) and BSS cleared
//   - the entry of each function the module replaces patched to jump to its C (por_patches, made by
//     tools/por_module/gen_glue.py), through the host's jump page below ITCM (port/nsp_mister/nsp_mister.c)
//   - the instruction cache cleared over the code, then crt0's own last steps and the game's main.
// crt0's CP15 and IRQ vector setup are left out: the host stands in for that hardware.

#include "por_module.h"

#include <stdio.h>

// Portrait of Ruin (USA, ACBE) as the decomp config describes it (decomp/extracted/arm9/arm9.yaml, decomp/config/arm9)
#define GAME_CODE 0x45424341u    // "ACBE"
#define MODULE_PARAMS 0x02000b5cu // build_info: autoload list, its end, autoload data, BSS start and end
#define CRT0_INIT 0x020be288u     // the C runtime's setup that crt0 calls
#define CRT0_STARTUP 0x02000b58u  // NitroStartUp, empty in PoR
#define CRT0_SINIT 0x020be3ecu    // the static initializers
#define GAME_MAIN 0x02000c3cu     // the game's NitroMain

#define JUMP_PAGE 0x01ff0000u
#define JUMP_PAGE_SIZE 0x2000u // the rest of the page is the host's (port/nsp_mister/gx_ports.c)
#define JUMP_SLOT 8u

static void Copy(void *dest, const void *src, unsigned int size) {
    unsigned char *d = dest;
    const unsigned char *s = src;
    while (size--) {
        *d++ = *s++;
    }
}

static void Zero(void *dest, unsigned int size) {
    unsigned char *d = dest;
    while (size--) {
        *d++ = 0;
    }
}

static unsigned int Read32(unsigned int offset) {
    unsigned int v = 0;
    pc_host->rom_read(offset, &v, 4);
    return v;
}

void por_clear_code_cache(unsigned int start, unsigned int end) {
    __builtin___clear_cache((char *)(PcAddress)start, (char *)(PcAddress)end);
}

// The 3D engine's ports, whose addresses in the game's literal pools move up to the host's alias, where the host sees
// each access (port/nsp_mister/gx_ports.c): the FIFO and command ports, GXSTAT and the registers after it. Likewise
// the other registers whose accesses do something at once: the timers, the VRAM banks, the divider and square root
static int IsPort(unsigned int address) {
    return (address >= 0x04000100u && address < 0x04000110u) || (address >= 0x04000240u && address < 0x0400024au) ||
           (address >= 0x04000280u && address < 0x040002c0u) || (address >= 0x04000400u && address < 0x04000608u);
}
#define GX_ALIAS 0x07000000u // DOS_GX_ALIAS

void por_redirect_gx_ports(unsigned int start, unsigned int end) {
    for (unsigned int at = (start + 3u) & ~3u; at + 4u <= end; at += 4) {
        unsigned int code = *(const unsigned int *)(PcAddress)at;
        // LDR Rd, [PC, #+-offset]
        if ((code & 0x0f7f0000u) != 0x051f0000u) {
            continue;
        }
        unsigned int offset = code & 0xfffu;
        unsigned int from = (code & 0x00800000u) ? at + 8u + offset : at + 8u - offset;
        if ((from & 3u) || from < start || from + 4u > end) {
            continue;
        }
        unsigned int *literal = (unsigned int *)(PcAddress)from;
        if (IsPort(*literal)) {
            *literal += GX_ALIAS;
        }
    }
}

// Where the ROM's overlays go in memory, from its overlay table: that is how an overlay that has just been loaded is
// told from data (por_bios.c). FS_ClearOverlayImage invalidates the instruction cache before the overlay is read, so
// that is too early to change its code; FS_StartOverlay flushes exactly the overlay's image once it is in place
#define MAX_OVERLAYS 128u // PoR has 119
static struct {
    unsigned int start, size;
} sOverlays[MAX_OVERLAYS];
static unsigned int sOverlayCount;

static void ReadOverlayTable(void) {
    unsigned int table = Read32(0x50), count = Read32(0x54) / 32u;
    for (unsigned int i = 0; i < count && i < MAX_OVERLAYS; i++) {
        sOverlays[i].start = Read32(table + i * 32u + 4u);
        sOverlays[i].size = Read32(table + i * 32u + 8u);
        sOverlayCount++;
    }
}

// An ARM BL at from to to
static unsigned int Bl(unsigned int from, unsigned int to) {
    return 0xEB000000u | (((to - (from + 8u)) >> 2) & 0x00FFFFFFu);
}

// No stylus needed for a new game's emblem (overlay 25, EDIT EMBLEM). The screen's OK, touch button 15, goes on only
// when the emblem isn't blank (func_ov025_022dc138, any of its 128 bytes set), and in its state 3 only B is read from
// the pad (func_02058c20, which gives result 2: back). Here the blank check always passes, and its 13 words that are
// then free hold a check of B or START: B gives result 2 as before, START result 1, as OK does, in r3, which the state
// takes in place of its constant 2. So START on EDIT EMBLEM takes the emblem as it is, blank or drawn
#define EMBLEM_BLANK_CHECK 0x022DC138u
#define EMBLEM_KEYS (EMBLEM_BLANK_CHECK + 8u)
#define EMBLEM_STATE3_CALL 0x022DB0D0u
#define EMBLEM_STATE3_RESULT 0x022DB0E8u
#define GAME_CANCEL_PRESSED 0x02058C20u
#define GAME_INPUT_POINTER 0x020CA580u

static void PatchEmblem(void) {
    volatile unsigned int *check = (volatile unsigned int *)(PcAddress)EMBLEM_BLANK_CHECK;
    volatile unsigned int *call = (volatile unsigned int *)(PcAddress)EMBLEM_STATE3_CALL;
    volatile unsigned int *result = (volatile unsigned int *)(PcAddress)EMBLEM_STATE3_RESULT;
    // push {lr} (stmdb); sub sp, sp, #4 / bl func_02058c20 / mov r0, #2
    if (check[0] != 0xE92D4000u || check[1] != 0xE24DD004u || *call != Bl(EMBLEM_STATE3_CALL, GAME_CANCEL_PRESSED) ||
        *result != 0xE3A00002u) {
        char line[160];
        snprintf(line, sizeof line,
                 "por: overlay 25 isn't as expected (%08x %08x %08x %08x), so the emblem screen still needs the stylus",
                 check[0], check[1], *call, *result);
        pc_host->log(line);
        return;
    }
    static const unsigned int keys[] = {
        0xE52DE004u, // push {lr}
        0,           // bl func_02058c20 (B, or the screen's back icon)
        0xE3500000u, // cmp r0, #0
        0x13A03002u, // movne r3, #2
        0x149DF004u, // popne {pc}
        0xE59F0014u, // ldr r0, [pc, #0x14] (the input's pointer, below)
        0xE5900000u, // ldr r0, [r0]
        0xE2800C62u, // add r0, r0, #0x6200
        0xE1D001BEu, // ldrh r0, [r0, #0x1e] (buttons pressed this frame)
        0xE2100008u, // ands r0, r0, #8 (START)
        0x13A03001u, // movne r3, #1
        0xE49DF004u, // pop {pc}
        GAME_INPUT_POINTER,
    };
    check[0] = 0xE3A00001u; // mov r0, #1
    check[1] = 0xE12FFF1Eu; // bx lr
    volatile unsigned int *at = (volatile unsigned int *)(PcAddress)EMBLEM_KEYS;
    for (unsigned int i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        at[i] = i == 1 ? Bl(EMBLEM_KEYS + 4u, GAME_CANCEL_PRESSED) : keys[i];
    }
    *call = Bl(EMBLEM_STATE3_CALL, EMBLEM_KEYS);
    *result = 0xE1A00003u; // mov r0, r3
}

int por_is_overlay(unsigned int start, unsigned int size) {
    for (unsigned int i = 0; i < sOverlayCount; i++) {
        if (sOverlays[i].start == start && sOverlays[i].size == size) {
            // In the log, to tell which parts of the game a run went through
            char line[64];
            snprintf(line, sizeof line, "por: overlay %u loaded", i);
            pc_host->log(line);
            if (i == 25u && start <= EMBLEM_STATE3_CALL && EMBLEM_BLANK_CHECK + 0x3Cu <= start + size) {
                PatchEmblem();
            }
            return 1;
        }
    }
    return 0;
}

static void Fail(const char *message) {
    pc_host->log(message);
    pc_host->unimplemented("PoR module start");
}

// The ARM9 binary and its autoloads, as the DS's boot and crt0 place them
static int Load(void) {
    if (Read32(0x0c) != GAME_CODE) {
        Fail("por: this ROM is not Castlevania: Portrait of Ruin (USA)");
        return 0;
    }
    unsigned int romOffset = Read32(0x20), ram = Read32(0x28), size = Read32(0x2c);
    if (!pc_host->rom_read(romOffset, (void *)(PcAddress)ram, size)) {
        Fail("por: reading the ARM9 binary failed");
        return 0;
    }
    const unsigned int *params = (const unsigned int *)(PcAddress)MODULE_PARAMS;
    unsigned int list = params[0], listEnd = params[1];
    const unsigned char *src = (const unsigned char *)(PcAddress)params[2];
    unsigned int bssStart = params[3], bssEnd = params[4];
    // The autoloads' data lies where BSS starts, so it is moved out before BSS is cleared
    for (unsigned int entry = list; entry < listEnd; entry += 12) {
        const unsigned int *e = (const unsigned int *)(PcAddress)entry;
        Copy((void *)(PcAddress)e[0], src, e[1]);
        Zero((void *)(PcAddress)(e[0] + e[1]), e[2]);
        src += e[1];
    }
    Zero((void *)(PcAddress)bssStart, bssEnd - bssStart);
    return 1;
}

// An ARM B, or a Thumb-2 B.W, from the function at addr to the jump slot at slot
static void PatchArm(unsigned int addr, unsigned int slot) {
    *(volatile unsigned int *)(PcAddress)addr = 0xea000000u | (((slot - addr - 8) >> 2) & 0x00ffffffu);
}

static void PatchThumb(unsigned int addr, unsigned int slot) {
    int offset = (int)(slot - (addr + 4));
    unsigned int s = (offset >> 24) & 1, i1 = (offset >> 23) & 1, i2 = (offset >> 22) & 1;
    unsigned int j1 = (~i1 ^ s) & 1, j2 = (~i2 ^ s) & 1;
    unsigned int imm10 = (offset >> 12) & 0x3ff, imm11 = (offset >> 1) & 0x7ff;
    volatile unsigned short *h = (volatile unsigned short *)(PcAddress)addr;
    h[0] = (unsigned short)(0xf000u | (s << 10) | imm10);
    h[1] = (unsigned short)(0x9000u | (j1 << 13) | (j2 << 11) | imm11);
}

static void Patch(void) {
    unsigned int slot = JUMP_PAGE;
    for (unsigned int i = 0; i < por_patch_count; i++) {
        const PorPatch *p = &por_patches[i];
        if (slot + JUMP_SLOT > JUMP_PAGE + JUMP_PAGE_SIZE) {
            Fail("por: the jump page is full");
            return;
        }
        volatile unsigned int *w = (volatile unsigned int *)(PcAddress)slot;
        if (p->addr & 1) {
            // Thumb: LDR.W PC, [PC, #0], the target after it (the slot is word aligned, so PC + 4 is the word)
            w[0] = 0xf000f8dfu;
            w[1] = (unsigned int)(PcAddress)p->fn;
            PatchThumb(p->addr & ~1u, slot);
        } else {
            // ARM: LDR PC, [PC, #-4], the target after it
            w[0] = 0xe51ff004u;
            w[1] = (unsigned int)(PcAddress)p->fn;
            PatchArm(p->addr, slot);
        }
        slot += JUMP_SLOT;
    }
    por_clear_code_cache(JUMP_PAGE, slot);
}

void NitroMain(void) {
    if (!Load()) {
        return;
    }
    ReadOverlayTable();
    por_redirect_gx_ports(0x01ff8000u, 0x02000000u);
    por_redirect_gx_ports(Read32(0x28), Read32(0x28) + Read32(0x2c));
    Patch();
    por_clear_code_cache(0x01ff8000u, 0x02000000u);
    por_clear_code_cache(0x02000000u, 0x02400000u);
    pc_host->log("por: game code loaded and patched, starting it");
    ((void (*)(void))(PcAddress)CRT0_INIT)();
    ((void (*)(void))(PcAddress)CRT0_STARTUP)();
    ((void (*)(void))(PcAddress)CRT0_SINIT)();
    ((void (*)(void))(PcAddress)GAME_MAIN)();
    Fail("por: the game's main returned");
}
