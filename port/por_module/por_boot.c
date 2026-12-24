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
#define JUMP_PAGE_SIZE 0x1fb0u // then the host's command call (HOST_COMMAND), the unlock setting (SETTING_UNLOCK), the host's port writer (HOST_PORT_WRITE) and the test room setting (SETTING_TEST_ROOM); the page from 0x2000 is the host's (port/nsp_mister/gx_ports.c)
#define JUMP_SLOT 8u
static unsigned int sNextSlot = JUMP_PAGE; // the jump page's first free slot, after the patches'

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

static int sTestArea;
static void PatchTestRoom(void);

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
            if (i == 27u && sTestArea >= 0) {
                PatchTestRoom();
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
    sNextSlot = slot;
    por_clear_code_cache(JUMP_PAGE, slot);
}

// The streaming thread's pacing (func_020614F0, the loop over its 32 jobs, at the lowest priority). It reads card
// data while VCOUNT is before line 183, or from 225 on, and between them marks the job deferred and goes round again
// at once: on the DS a spin through vblank that the interrupts and the other threads cut into. Here game code that
// spins is stopped only after about 5 ms (host/preempt.c), and the fixed clock then goes on only to the next event,
// which in a voiced scene is soon: the spin took a large part of each frame and the game ran at half speed. The loop's
// VCOUNT read is now a call: in the window it waits for line 225 as the DS's time would pass, taking the interrupts
// as OS_Halt does, and gives the line then
#define LOADER_VCOUNT_READ 0x020617FCu // ldrh r2, [r1] with r1 = 0x04000006
#define LINE_NS 63556ull               // 2,130 cycles of the 33.51 MHz bus
#define REG_VCOUNT (*(volatile unsigned short *)(PcAddress)0x04000006u)

void pc_os_dispatch_irqs(void); // the SDK layer's (sdk/nitro/os/os_interrupt.c)

unsigned int por_loader_vcount(void) {
    pc_host->hw_update();
    unsigned int line = REG_VCOUNT;
    for (int guard = 0; line >= 183u && line <= 224u && guard < 64; guard++) {
        pc_host->hw_wait(pc_host->time_ns() + (225u - line) * LINE_NS);
        pc_os_dispatch_irqs();
        pc_host->hw_update();
        line = REG_VCOUNT;
    }
    return line;
}

// The loop's registers but r2 kept around the call, r2 the line. ARM, entered with BL from the game's ARM code
void por_loader_vcount_veneer(void);
__asm__(".text\n"
        ".arm\n"
        ".align 2\n"
        ".globl por_loader_vcount_veneer\n"
        ".type por_loader_vcount_veneer, %function\n"
        "por_loader_vcount_veneer:\n"
        "    push {r0, r1, r3, r12, lr}\n"
        "    sub sp, sp, #4\n"
        "    bl por_loader_vcount\n"
        "    mov r2, r0\n"
        "    add sp, sp, #4\n"
        "    pop {r0, r1, r3, r12, pc}\n"
        ".size por_loader_vcount_veneer, .-por_loader_vcount_veneer\n");

static void PatchLoader(void) {
    volatile unsigned int *read = (volatile unsigned int *)(PcAddress)LOADER_VCOUNT_READ;
    if (*read != 0xE1D120B0u || sNextSlot + JUMP_SLOT > JUMP_PAGE + JUMP_PAGE_SIZE) {
        pc_host->log("por: the streaming loop isn't as expected, so it spins through vblank");
        return;
    }
    volatile unsigned int *w = (volatile unsigned int *)(PcAddress)sNextSlot;
    w[0] = 0xe51ff004u; // ldr pc, [pc, #-4]
    w[1] = (unsigned int)(PcAddress)por_loader_vcount_veneer;
    *read = Bl(LOADER_VCOUNT_READ, sNextSlot);
    por_clear_code_cache(sNextSlot, sNextSlot + JUMP_SLOT);
    sNextSlot += JUMP_SLOT;
}

// The streaming thread's main loop (func_02061C9C) calls func_0206149C, its pass over the card jobs and the voice
// streams, and goes round again at once while the pass says there is work; it sleeps only when none is left. While a
// voice plays there always is, so the thread never sleeps: on the DS it uses the time the other threads leave, a few
// microseconds a pass. Here a pass costs real time while the fixed clock moves 30 ns for each host call in it, so a
// voiced scene made some 4,200 passes a frame (each locking mutexes and waking threads) and ran at 35 fps on the
// MiSTer. After a pass with work, the thread now waits a line of the DS's time, taking the interrupts
#define STREAM_PASS_CALL 0x02061CCCu // bl func_0206149C
#define STREAM_PASS 0x0206149Cu

void por_stream_pace(void) {
    pc_host->hw_wait(pc_host->time_ns() + LINE_NS);
    pc_os_dispatch_irqs();
}

// Called with BL from the loop in place of its BL to the pass, which it makes; the pass's result kept in r0
void por_stream_pass_veneer(void);
__asm__(".text\n"
        ".arm\n"
        ".align 2\n"
        ".globl por_stream_pass_veneer\n"
        ".type por_stream_pass_veneer, %function\n"
        "por_stream_pass_veneer:\n"
        "    push {r4, lr}\n"
        "    movw r12, #0x149c\n"
        "    movt r12, #0x0206\n"
        "    blx r12\n"
        "    mov r4, r0\n"
        "    cmp r0, #0\n"
        "    blne por_stream_pace\n"
        "    mov r0, r4\n"
        "    pop {r4, pc}\n"
        ".size por_stream_pass_veneer, .-por_stream_pass_veneer\n");

static void PatchStreamPace(void) {
    volatile unsigned int *call = (volatile unsigned int *)(PcAddress)STREAM_PASS_CALL;
    if (*call != Bl(STREAM_PASS_CALL, STREAM_PASS) || sNextSlot + JUMP_SLOT > JUMP_PAGE + JUMP_PAGE_SIZE) {
        pc_host->log("por: the streaming thread's loop isn't as expected, so it runs unpaced");
        return;
    }
    volatile unsigned int *w = (volatile unsigned int *)(PcAddress)sNextSlot;
    w[0] = 0xe51ff004u; // ldr pc, [pc, #-4]
    w[1] = (unsigned int)(PcAddress)por_stream_pass_veneer;
    *call = Bl(STREAM_PASS_CALL, sNextSlot);
    por_clear_code_cache(sNextSlot, sNextSlot + JUMP_SLOT);
    sNextSlot += JUMP_SLOT;
}

// The sprite part's quad (func_0200370C, called for each part by the two sprite drawers func_02003314 and its twin):
// BEGIN_VTXS(quads), four times TEXCOORD, NORMAL, COLOR and VTX_16, END_VTXS. ~510 a frame in the castle's first
// rooms, 25 port writes each, and each of the game's stores to a port goes through a stub of the host's
// (port/nsp_mister/gx_ports.c): the game's thread had no time left there on the MiSTer. The same words, worked out as
// the game's code does, now go through the SDK layer's way to the ports. x and y are the part's centre, attr its tile
// (bits 0-11: column in bits 0-2, row above), horizontal flip (bit 17) and vertical flip (bit 18); the result is unused
#define SPRITE_QUAD 0x0200370Cu
#define REG32(addr) (*(volatile unsigned int *)pc_hw_reg(addr))
void *pc_hw_reg(PcAddress addr); // the SDK layer's (sdk/host.c)
// The host's 3D port writer and DMA catch-up, as the game's stores reach them (port/nsp_mister/nsp_mister.c puts them
// here), without the register path's storage slot and its flush: 8.4 % of the samples down to 5.4 % under qemu
#define HOST_PORT_WRITE 0x01FF1FB8u
typedef void (*PortWrite)(PcAddress addr, unsigned int word);
#define PORT(addr, word) (write != 0 ? write((addr), (word)) : (void)(REG32(addr) = (word)))
// The host's whole command (pc_gpu3d_command, host/gpu3d.c), which the port writer's words add up to, without its
// taking them in one by one: CMD for a command of one word at its port, VTX16 for VTX_16's two
#define HOST_COMMAND 0x01FF1FB0u
typedef void (*Command)(unsigned int command, unsigned int p0, unsigned int p1);
#define CMD(addr, word)                                                                                                \
    (command != 0 ? command(((addr) - 0x04000400u) / 4u, (word), 0) : PORT((addr), (word)))
#define VTX16(xy, z)                                                                                                   \
    (command != 0 ? command(0x23u, (xy), (z)) : (PORT(0x0400048Cu, (xy)), PORT(0x0400048Cu, (z))))

static inline unsigned int Low16(int v) {
    return (unsigned int)v & 0xffffu;
}

static inline int Sext16(unsigned int v) {
    return (int)(v << 16) >> 16;
}

static unsigned int sSpriteQuads; // counted for a test room's report (TestRoomReport)

void por_sprite_quad(int x, int y, unsigned int attr) {
    sSpriteQuads++;
    unsigned int tile = attr & 0xfffu;
    unsigned int s0 = (tile & 7u) << 16, t0 = (tile >> 3) << 16;
    unsigned int s1 = s0 + 0x10000u, t1 = t0 + 0x10000u;
    int dx = 8, dy = 8;
    if (attr & (1u << 17)) {
        s0 -= 0x400u, s1 -= 0x400u, dx = -8;
    }
    if (attr & (1u << 18)) {
        t1 -= 0x400u, t0 -= 0x400u, dy = -8;
    }
    // The texture coordinates as 12.4, from 16.16 by the game's shifts
    unsigned int S0 = Low16((int)(s0 << 8) >> 16), T0 = Low16((int)(t0 << 8) >> 16);
    unsigned int S1 = Low16((int)(s1 << 8) >> 16), T1 = Low16((int)(t1 << 8) >> 16);
    unsigned int left = Low16(Sext16((unsigned int)(x - dx))), right = Low16(Sext16((unsigned int)(x + dx)));
    unsigned int top = Low16(Sext16((unsigned int)(y - dy))), bottom = Low16(Sext16((unsigned int)(y + dy)));
    const unsigned int texcoord[4] = {S0 | T0 << 16, S0 | T1 << 16, S1 | T1 << 16, S1 | T0 << 16};
    const unsigned int xy[4] = {left | top << 16, left | bottom << 16, right | bottom << 16, right | top << 16};

    const PortWrite write = *(PortWrite volatile *)(PcAddress)HOST_PORT_WRITE;
    const Command command = *(Command volatile *)(PcAddress)HOST_COMMAND;
    if (write != 0) {
        // A transfer to the FIFO started before the quad comes before it; none starts during it
        (*(void (*volatile *)(void))(PcAddress)(HOST_PORT_WRITE + 4u))();
    }
    CMD(0x04000500u, 1); // BEGIN_VTXS: quads
    for (int i = 0; i < 4; i++) {
        CMD(0x04000488u, texcoord[i]);
        CMD(0x04000484u, 0x1ff00000u); // NORMAL: (0, 0, -1)
        // COLOR: the game's current sprite color, read again for each vertex as the game's code does
        unsigned int base = *(volatile unsigned int *)(PcAddress)0x020CA580u;
        CMD(0x04000480u, *(volatile unsigned short *)(PcAddress)(base + 0x562Cu));
        VTX16(xy[i], 0); // VTX_16: x, y and z
    }
    CMD(0x04000504u, 0); // END_VTXS
}

// The strip drawer (func_02067940, its one caller draws the castle's 3D towers and their like): two halves of 32 quads,
// each POLYGON_ATTR, BEGIN_VTXS, four times TEXCOORD, COLOR (func_0202BFE0) and VTX_16, END_VTXS. In the keep's
// stairway some 440 quads a frame, 7,100 of the frame's 11,500 stores to the ports, each through a stub of the host's.
// The same words, worked out as the game's code does, step for step, now go straight to the host's port writer.
// Modes (arg5 >> 1) other than 0, 1 and 2, which leave three of the game's registers as they were, run the game's code
#define STRIP_DRAW 0x02067940u
#define SET_COLOR 0x0200FF48u // func_0200FF48: the sprite color from three bytes, into base + 0x562C

static unsigned int sStripTrampoline;
static unsigned int sStripQuads;

static inline int S16(int v) {
    return (int)((unsigned int)v << 16) >> 16;
}
// The game's x / 32, cut towards 0
static inline int Div32(int v) {
    return (int)((unsigned int)v + ((unsigned int)(v >> 4) >> 27)) >> 5;
}
// The same, as the 16 bits the game keeps of it
static inline int Div32S16(int v) {
    return (int)(((unsigned int)v + ((unsigned int)(v >> 4) >> 27)) << 11) >> 16;
}
// 20.12 to the 12.4 that TEXCOORD and VTX_16 take, as 16 bits
static inline unsigned int Mid16(int v) {
    return (unsigned int)((int)((unsigned int)v << 8) >> 16) & 0xffffu;
}

int por_strip_draw(unsigned char *obj, unsigned char *p, int a2, int a3, int arg5, int arg6) {
    const int mode = arg5 >> 1;
    if (mode < 0 || mode > 2 || sStripTrampoline == 0) {
        static int reported;
        if (!reported) {
            reported = 1;
            pc_host->log("por: the strip drawer in a mode of its own; the game's code draws it");
        }
        return ((int (*)(unsigned char *, unsigned char *, int, int, int, int))(PcAddress)sStripTrampoline)(
            obj, p, a2, a3, arg5, arg6);
    }
    const PortWrite write = *(PortWrite volatile *)(PcAddress)HOST_PORT_WRITE;
    const Command command = *(Command volatile *)(PcAddress)HOST_COMMAND;
    if (write != 0) {
        (*(void (*volatile *)(void))(PcAddress)(HOST_PORT_WRITE + 4u))();
    }
    void (*const setColor)(const signed char *) = (void (*)(const signed char *))(PcAddress)SET_COLOR;
    volatile unsigned short *const p16 = (volatile unsigned short *)p;
    volatile short *const ps16 = (volatile short *)p;
    const unsigned int flags = *(volatile unsigned int *)(obj + 0x74);
    const int halfW = (int)p16[4] >> 1, halfH = (int)p16[5] >> 1;
    const int zs = (flags & 0x200u) ? 0 : S16(a2 * -6);
    const unsigned int z = (unsigned int)zs & 0xffffu;
    volatile int *const table = *(volatile int *volatile *)(obj + 0x158);
    const int alphaStep = Div32((int)((unsigned int)arg6 << 12));
    const int odd = arg5 & 1;
    int r6, r7, r8;
    if (mode == 0) {
        r7 = 0x1f, r8 = 0x1d, r6 = 0x1f;
    } else if (mode == 1) {
        r8 = 0x1f, r7 = 0x1c, r6 = 0x1f;
    } else {
        r8 = 0x1f, r6 = 0x1c, r7 = 0x1f;
    }
    int x34 = 0, x38 = 0, x3c = 0, r11 = 0;
    for (int h = 0; h < 2; h++) {
        sStripQuads += 32;
        const int p6 = (int)((unsigned int)(int)ps16[3] << 12);
        int s10 = (int)((unsigned int)(int)ps16[2] << 12);
        const int span = (int)((unsigned int)p16[5] << 12); // ((p6 + p0a) << 12) - (p6 << 12)
        const int w = p16[4];
        const int baseX = (int)*(volatile short *)(obj + 0xa0) + ps16[0];
        if (h == 0) {
            const int r2 = S16(halfW + baseX - 0x40);
            r11 = S16(halfW + r2);
            x34 = S16(r2 - w * 4);
            x38 = S16(r2 - w);
            x3c = r11;
        } else {
            const int r2 = S16(halfW + baseX + 0x40);
            const int r9 = S16(r2 - halfW);
            x3c = S16(r2 + w * 4);
            x34 = r9;
            x38 = r9;
        }
        const int baseY = (int)*(volatile short *)(obj + 0xa2) + ps16[1];
        const int ip = S16(halfH + baseY - (odd ? 0x20 : 0x60));
        int s0c;
        if (*(volatile unsigned int *)(obj + 0x74) & 0x80u) {
            s0c = s10 + (int)((unsigned int)w << 12);
        } else {
            s0c = s10;
            s10 = s10 + (int)((unsigned int)w << 12);
        }
        const int top = S16(ip - halfH);
        const int height = S16(ip + halfH) - top;
        const int tStep = Div32(span);
        int y40 = top;
        const int yStep = Div32S16(height);
        int y44 = S16(y40 + yStep);
        const int xStep = Div32S16(halfW + w * 3);
        int rowTop = p6, rowBottom = p6 + tStep;
        if (h != 0) {
            r11 = S16(x3c - xStep);
        } else {
            x38 = S16(x34 + xStep);
        }
        const int scale = a3 * table[arg5];
        if (p6 + scale >= 0x780000) {
            table[arg5] = 1;
        }
        for (int i = 0; i < 32; i++) {
            int alpha = (alphaStep * (32 - i)) >> 12;
            if (alpha < 1) {
                alpha = 1;
            }
            const unsigned int t0 = Mid16(rowTop + scale);
            const unsigned int attr = (unsigned int)obj[0x71] | (unsigned int)*(volatile unsigned short *)(obj + 0x8c) << 4 |
                                      0xc0u;
            CMD(0x040004A4u, (unsigned int)*(volatile unsigned short *)(obj + 0x8e) | attr |
                                  (unsigned int)obj[0x20] << 24 | (unsigned int)alpha << 16);
            CMD(0x04000500u, 1);
            const signed char rgb[4] = {(signed char)r8, (signed char)r7, (signed char)r6, 0};
            const unsigned int y40u = (unsigned int)y40 & 0xffffu, y44u = (unsigned int)y44 & 0xffffu;
            const unsigned int t1 = Mid16(rowBottom + scale);
#define STRIP_COLOR()                                                                                                  \
    do {                                                                                                               \
        setColor(rgb);                                                                                                 \
        unsigned int base = *(volatile unsigned int *)(PcAddress)0x020CA580u;                                          \
        CMD(0x04000480u, *(volatile unsigned short *)(PcAddress)(base + 0x562Cu));                                    \
    } while (0)
            CMD(0x04000488u, Mid16(s0c + table[i + 12]) | t0 << 16);
            STRIP_COLOR();
            VTX16(((unsigned int)x34 & 0xffffu) | y40u << 16, z);
            CMD(0x04000488u, Mid16(s0c + table[i + 13]) | t1 << 16);
            STRIP_COLOR();
            VTX16(((unsigned int)x38 & 0xffffu) | y44u << 16, z);
            CMD(0x04000488u, Mid16(s10 + table[i + 13]) | t1 << 16);
            STRIP_COLOR();
            VTX16(((unsigned int)r11 & 0xffffu) | y44u << 16, z);
            CMD(0x04000488u, Mid16(s10 + table[i + 12]) | t0 << 16);
            STRIP_COLOR();
#undef STRIP_COLOR
            VTX16(((unsigned int)x3c & 0xffffu) | y40u << 16, z);
            if (h != 0) {
                x3c = r11;
            }
            CMD(0x04000504u, 0);
            rowTop = rowBottom;
            rowBottom += tStep;
            y40 = y44;
            y44 = S16(y44 + yStep);
            if (h != 0) {
                r11 = S16(r11 - xStep);
            } else {
                x34 = x38;
                x38 = S16(x38 + xStep);
            }
        }
    }
    return 2;
}

static void PatchStripDraw(void) {
    volatile unsigned int *code = (volatile unsigned int *)(PcAddress)STRIP_DRAW;
    if (code[0] != 0xE92D4FF0u || code[1] != 0xE24DD084u || code[2] != 0xE58D0000u ||
        sNextSlot + 2u * JUMP_SLOT > JUMP_PAGE + JUMP_PAGE_SIZE) {
        char line[128];
        snprintf(line, sizeof line, "por: the strip drawer's code isn't as expected (%08x %08x %08x); left as it is",
                 code[0], code[1], code[2]);
        pc_host->log(line);
        return;
    }
    // The game's code from its third instruction, for the modes the module leaves to it
    volatile unsigned int *t = (volatile unsigned int *)(PcAddress)sNextSlot;
    t[0] = code[0];
    t[1] = code[1];
    t[2] = 0xe51ff004u; // ldr pc, [pc, #-4]
    t[3] = STRIP_DRAW + 8u;
    por_clear_code_cache(sNextSlot, sNextSlot + 2u * JUMP_SLOT);
    sStripTrampoline = sNextSlot;
    sNextSlot += 2u * JUMP_SLOT;
    code[0] = 0xe51ff004u;
    code[1] = (unsigned int)(PcAddress)por_strip_draw;
    por_clear_code_cache(STRIP_DRAW, STRIP_DRAW + 8u);
}

// A test mode that starts the game in a chosen room, for speed runs over the whole game (run_por.sh tour), as DoS's
// port had. POR_TEST_ROOM=<area>:<sector>:<room>[:<x>:<y>[:<save slot>]], in decimal, x and y in pixels (default 128,
// 96, as DSVEdit's), the save slot default 0. It does what DSVEdit's room test does (LagoLunatic/DSVEdit,
// asm/por_room_test.asm, MIT): the state function of overlay 27 becomes one that sets the game's state to 0 (loading a
// save), loads the save, puts the player in the room and returns 0. The addresses are DSVEdit's, for PoR (USA)
#define TEST_STATE 0x022E01A0u
#define GAME_STATE 0x020F6284u
#define LOAD_SAVE 0x02042FA4u
#define PLAYER_PLACE 0x021119A0u // area at +0x0A, sector +0x0B, room +0x0C, x +0x1C, y +0x20 (20.12)
// The module's libc has no environment: the host copies POR_TEST_ROOM here (port/nsp_mister/nsp_mister.c), before
// the jump slots, which never reach so far
#define SETTING_TEST_ROOM 0x01FF1FC0u

static int sTestArea = -1;
static int sTestSector, sTestRoom, sTestX = 128, sTestY = 96, sTestSlot;

int por_test_room_state(void) {
    *(volatile unsigned int *)(PcAddress)GAME_STATE = 0;
    ((void (*)(int))(PcAddress)LOAD_SAVE)(sTestSlot);
    volatile unsigned char *place = (volatile unsigned char *)(PcAddress)PLAYER_PLACE;
    place[0x0A] = (unsigned char)sTestArea;
    place[0x0B] = (unsigned char)sTestSector;
    place[0x0C] = (unsigned char)sTestRoom;
    *(volatile unsigned int *)(PcAddress)(PLAYER_PLACE + 0x1Cu) = (unsigned int)sTestX << 12;
    *(volatile unsigned int *)(PcAddress)(PLAYER_PLACE + 0x20u) = (unsigned int)sTestY << 12;
    char line[128];
    snprintf(line, sizeof line, "por-test: area %d sector %d room %d from save slot %d, at frame %u", sTestArea,
             sTestSector, sTestRoom, sTestSlot, pc_host->frame_count());
    pc_host->log(line);
    return 0;
}

// In a test room the player can't die: the room's save is loaded without its HP being put in place (the HUD shows 0,
// and the first hit ends the game), so at every vblank HP and MP are made their maximums. Found by RAM: 128, 128, 80,
// 80 in a new game, the same words 0, 128, 5, 80 in a test room
#define PLAYER_HP 0x0211216Cu // HP, max HP, MP, max MP, halfwords

// POR_UNLOCK=1 (a test setting for PC runs): the game's flags of what is unlocked are the byte at 17 in the
// system data that func_020432AC gives (0x0213D348). Every check of them in the menus (DSVEdit's
// por_unlock_everything.asm: overlays 25, 26 and 32) reads that byte: 0x40 the game beaten (the mode select, boss rush
// courses 2 and 3), 0x02 Richter, 0x04 the Sisters, 0x08 Old Axe Armor, 0x10 the sound mode. They are set at every
// vblank, so a save read since keeps them, and the game writes them into the save it makes
#define SETTING_UNLOCK 0x01FF1FB4u
#define UNLOCK_FLAGS 0x0213D359u
#define UNLOCK_ALL 0x5Eu

// A test room's report, to choose rooms for the tour: over frames 150-269 the sprite quads each frame (the 3D polygons
// are in the GPU's frame log, DOS_FRAME_LOG), and what the display does: alpha blending or brightness (BLDCNT), the
// 3D engine's fog and alpha (DISP3DCNT), and a rotated or scaled BG (an affine BG on with a matrix other than 1:1) on
// either screen. One line at frame 270
#define REPORT_FROM 150u
#define REPORT_AT 270u

static unsigned int ReadIo32(unsigned int addr) {
    return *(volatile unsigned int *)(PcAddress)addr;
}

static unsigned short ReadIo16(unsigned int addr) {
    return *(volatile unsigned short *)(PcAddress)addr;
}

// Whether the engine at base (0x04000000 main, 0x04001000 sub) shows an affine BG that is rotated or scaled
static int Affine(unsigned int base) {
    unsigned int dispcnt = ReadIo32(base), mode = dispcnt & 7u;
    int found = 0;
    for (unsigned int bg = 2; bg <= 3; bg++) {
        int affine = bg == 3 ? mode >= 1 && mode <= 5 : mode >= 2 && mode <= 5;
        if (affine && (dispcnt & (1u << (8 + bg)))) {
            unsigned int at = base + (bg == 2 ? 0x20u : 0x30u);
            if (ReadIo16(at) != 0x100u || ReadIo16(at + 2u) != 0u) {
                found = 1;
            }
        }
    }
    return found;
}

static void TestRoomReport(void) {
    static unsigned int lastQuads, frames, quads, quadsMax, blend, fog, alpha3d, affineMain, affineSub;
    unsigned int frame = pc_host->frame_count();
    unsigned int q = sSpriteQuads - lastQuads;
    lastQuads = sSpriteQuads;
    if (frame < REPORT_FROM || frame > REPORT_AT) {
        return;
    }
    if (frame < REPORT_AT) {
        frames++, quads += q;
        quadsMax = q > quadsMax ? q : quadsMax;
        unsigned int effect = (ReadIo16(0x04000050u) >> 6) & 3u, effectSub = (ReadIo16(0x04001050u) >> 6) & 3u;
        blend |= (effect == 1u ? 1u : effect != 0u ? 2u : 0u) | (effectSub == 1u ? 4u : effectSub != 0u ? 8u : 0u);
        unsigned int d3 = ReadIo16(0x04000060u);
        fog |= (d3 >> 7) & 1u, alpha3d |= (d3 >> 3) & 1u;
        affineMain |= (unsigned int)Affine(0x04000000u), affineSub |= (unsigned int)Affine(0x04001000u);
        return;
    }
    char line[200];
    snprintf(line, sizeof line,
             "por-scan: %d:%d:%d sprite quads %u avg %u max, blend %x fog %u alpha3d %u affine main %u sub %u",
             sTestArea, sTestSector, sTestRoom, frames ? quads / frames : 0,
             quadsMax, blend, fog, alpha3d, affineMain, affineSub);
    pc_host->log(line);
}

// The SDK layer's hook at each vblank interrupt (sdk/nitro/os/os_interrupt.c, weak there)
void pc_debug_vblank(void) {
    if (*(volatile unsigned int *)(PcAddress)SETTING_UNLOCK != 0) {
        *(volatile unsigned char *)(PcAddress)UNLOCK_FLAGS |= UNLOCK_ALL;
    }
    if (sTestArea < 0) {
        return;
    }
    volatile unsigned short *stats = (volatile unsigned short *)(PcAddress)PLAYER_HP;
    if (stats[1] != 0) {
        stats[0] = stats[1];
    }
    if (stats[3] != 0) {
        stats[2] = stats[3];
    }
    TestRoomReport();
}

static int ParseInt(const char **s, int *out) {
    int v = 0, digits = 0;
    while (**s >= '0' && **s <= '9') {
        v = v * 10 + (*(*s)++ - '0');
        digits++;
    }
    if (digits) {
        *out = v;
    }
    if (**s == ':') {
        (*s)++;
    }
    return digits;
}

static void ReadTestRoom(void) {
    const char *s = (const char *)(PcAddress)SETTING_TEST_ROOM;
    if (*s == 0) {
        return;
    }
    int area = -1;
    if (!ParseInt(&s, &area) || !ParseInt(&s, &sTestSector) || !ParseInt(&s, &sTestRoom)) {
        pc_host->log("por-test: POR_TEST_ROOM is <area>:<sector>:<room>[:<x>:<y>[:<slot>]]");
        return;
    }
    ParseInt(&s, &sTestX);
    ParseInt(&s, &sTestY);
    ParseInt(&s, &sTestSlot);
    sTestArea = area;
}

static void PatchTestRoom(void) {
    volatile unsigned int *code = (volatile unsigned int *)(PcAddress)TEST_STATE;
    if (code[0] != 0xE92D4030u || code[1] != 0xE24DD00Cu) {
        pc_host->log("por-test: overlay 27's state isn't as expected, so no test room");
        return;
    }
    code[0] = 0xe51ff004u; // ldr pc, [pc, #-4]
    code[1] = (unsigned int)(PcAddress)por_test_room_state;
    por_clear_code_cache(TEST_STATE, TEST_STATE + 8u);
}

static void PatchSpriteQuad(void) {
    volatile unsigned int *code = (volatile unsigned int *)(PcAddress)SPRITE_QUAD;
    if (code[0] != 0xE92D4FF0u || code[1] != 0xE24DD004u || code[2] != 0xE59F31BCu) {
        char line[128];
        snprintf(line, sizeof line, "por: the sprite quad's code isn't as expected (%08x %08x %08x); left as it is",
                 code[0], code[1], code[2]);
        pc_host->log(line);
        return;
    }
    code[0] = 0xe51ff004u; // ldr pc, [pc, #-4]
    code[1] = (unsigned int)(PcAddress)por_sprite_quad;
    por_clear_code_cache(SPRITE_QUAD, SPRITE_QUAD + 8u);
}

void NitroMain(void) {
    if (!Load()) {
        return;
    }
    ReadOverlayTable();
    por_redirect_gx_ports(0x01ff8000u, 0x02000000u);
    por_redirect_gx_ports(Read32(0x28), Read32(0x28) + Read32(0x2c));
    Patch();
    PatchLoader();
    PatchStreamPace();
    PatchSpriteQuad();
    PatchStripDraw();
    ReadTestRoom();
    por_clear_code_cache(0x01ff8000u, 0x02000000u);
    por_clear_code_cache(0x02000000u, 0x02400000u);
    pc_host->log("por: game code loaded and patched, starting it");
    ((void (*)(void))(PcAddress)CRT0_INIT)();
    ((void (*)(void))(PcAddress)CRT0_STARTUP)();
    ((void (*)(void))(PcAddress)CRT0_SINIT)();
    ((void (*)(void))(PcAddress)GAME_MAIN)();
    Fail("por: the game's main returned");
}
