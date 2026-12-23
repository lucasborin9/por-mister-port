// dos-mister: the DoS module's start (docs/native-port-plan.md, M4).
//
// The game's own ARM code runs in place at its DS addresses, read from the player's ROM at start; NitroSDK-PC's SDK
// layer and the decompiled C in this module take over function by function. NitroMain here does what the DS's boot
// and the game's crt0 do before the game's main:
//   - the ARM9 binary from the ROM to main RAM (DoS's is not compressed), its autoloads (ITCM, DTCM) and BSS cleared
//   - the entry of each function the module replaces patched to jump to its C (dos_patches, made by
//     tools/dos_module/gen_glue.py), through the host's jump page below ITCM (port/nsp_mister/nsp_mister.c)
//   - the instruction cache cleared over the code, then crt0's own last steps and the game's main.
// crt0's CP15 and IRQ vector setup are left out: the host stands in for that hardware.

#include "dos_module.h"

#include <stdio.h>

// DoS (USA, ACVE) as the decomp config describes it (decomp/extracted/arm9/arm9.yaml, decomp/config/arm9)
#define GAME_CODE 0x45564341u    // "ACVE"
#define MODULE_PARAMS 0x02000b00u // build_info: autoload list, its end, autoload data, BSS start and end
#define CRT0_INIT 0x02075f18u     // the C runtime's setup that crt0 calls
#define CRT0_STARTUP 0x02000afcu  // NitroStartUp, empty in DoS
#define CRT0_SINIT 0x02076100u    // the static initializers
#define GAME_MAIN 0x02000b24u     // the game's NitroMain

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

void dos_clear_code_cache(unsigned int start, unsigned int end) {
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

void dos_redirect_gx_ports(unsigned int start, unsigned int end) {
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
// told from data (dos_bios.c). FS_ClearOverlayImage invalidates the instruction cache before the overlay is read, so
// that is too early to change its code; FS_StartOverlay flushes exactly the overlay's image once it is in place
#define MAX_OVERLAYS 64u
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

int dos_is_overlay(unsigned int start, unsigned int size) {
    for (unsigned int i = 0; i < sOverlayCount; i++) {
        if (sOverlays[i].start == start && sOverlays[i].size == size) {
            // In the log, to tell which parts of the game a run went through
            char line[64];
            snprintf(line, sizeof line, "dos: overlay %u loaded", i);
            pc_host->log(line);
            return 1;
        }
    }
    return 0;
}

static void Fail(const char *message) {
    pc_host->log(message);
    pc_host->unimplemented("DoS module start");
}

// The ARM9 binary and its autoloads, as the DS's boot and crt0 place them
static int Load(void) {
    if (Read32(0x0c) != GAME_CODE) {
        Fail("dos: this ROM is not Castlevania: Dawn of Sorrow (USA)");
        return 0;
    }
    unsigned int romOffset = Read32(0x20), ram = Read32(0x28), size = Read32(0x2c);
    if (!pc_host->rom_read(romOffset, (void *)(PcAddress)ram, size)) {
        Fail("dos: reading the ARM9 binary failed");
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
    for (unsigned int i = 0; i < dos_patch_count; i++) {
        const DosPatch *p = &dos_patches[i];
        if (slot + JUMP_SLOT > JUMP_PAGE + JUMP_PAGE_SIZE) {
            Fail("dos: the jump page is full");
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
    dos_clear_code_cache(JUMP_PAGE, slot);
}

void NitroMain(void) {
    if (!Load()) {
        return;
    }
    ReadOverlayTable();
    dos_redirect_gx_ports(0x01ff8000u, 0x02000000u);
    dos_redirect_gx_ports(Read32(0x28), Read32(0x28) + Read32(0x2c));
    Patch();
    dos_clear_code_cache(0x01ff8000u, 0x02000000u);
    dos_clear_code_cache(0x02000000u, 0x02400000u);
    pc_host->log("dos: game code loaded and patched, starting it");
    ((void (*)(void))(PcAddress)CRT0_INIT)();
    ((void (*)(void))(PcAddress)CRT0_STARTUP)();
    ((void (*)(void))(PcAddress)CRT0_SINIT)();
    ((void (*)(void))(PcAddress)GAME_MAIN)();
    Fail("dos: the game's main returned");
}
