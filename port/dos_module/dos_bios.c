// dos-mister: stand-ins for the DS BIOS calls and the CPU cache operations that DoS's ARM code makes, which a Linux
// program can't (a BIOS call's SWI is a system call there, and CP15 is privileged). The game's BIOS stubs and cache
// functions are patched to these (tools/dos_module/extra_patches.txt); the BIOS calls that NitroSDK-PC's SDK layer
// already has (SVC_CpuSet and the like) go straight to it. Behaviour as GBATEK describes the BIOS.

#include "dos_module.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;

void OS_Halt(void);

// DTCM's last words hold the interrupt check flags that the SDK's IRQ handling sets and IntrWait waits on
#define INTR_CHECK (*(volatile u32 *)0x027c3ff8u)

// IntrWait(discard, mask): waits until one of the interrupts in mask has happened since (or, with discard 0, before)
void dos_bios_intr_wait(u32 discard, u32 mask) {
    if (discard) {
        INTR_CHECK &= ~mask;
    }
    while (!(INTR_CHECK & mask)) {
        OS_Halt();
    }
    INTR_CHECK &= ~mask;
}

void dos_bios_vblank_intr_wait(void) {
    dos_bios_intr_wait(1, 1);
}

void dos_bios_halt(void) {
    OS_Halt();
}

// Div(numerator, denominator): the quotient in r0 and the remainder in r1, as a 64-bit result returns them
u64 dos_bios_div(s32 num, s32 den) {
    if (den == 0) {
        return 0;
    }
    s32 q = num / den, r = num % den;
    return (u64)(u32)q | (u64)(u32)r << 32;
}

s32 dos_bios_mod(s32 num, s32 den) {
    return den == 0 ? 0 : num % den;
}

u32 dos_bios_is_debugger(void) {
    return 0;
}

void dos_bios_soft_reset(void) {
    pc_host->reset(0);
}

// RLUnCompReadNormalWrite8bit(src, dst): run-length data with a 4-byte header (size in bits 8..31)
void dos_bios_rl_uncomp8(const void *src, void *dst) {
    const u8 *s = src;
    u8 *d = dst;
    u32 size = (s[1] | s[2] << 8 | s[3] << 16);
    s += 4;
    while (size > 0) {
        u8 flag = *s++;
        u32 n;
        if (flag & 0x80) {
            n = (flag & 0x7f) + 3;
            u8 v = *s++;
            for (u32 i = 0; i < n && size > 0; i++, size--) {
                *d++ = v;
            }
        } else {
            n = (flag & 0x7f) + 1;
            for (u32 i = 0; i < n && size > 0; i++, size--) {
                *d++ = *s++;
            }
        }
    }
}

// The BIOS calls DoS has that read through callbacks or Huffman-code, not seen used yet: they stop, naming themselves
void dos_bios_unused_lz_callback(void) {
    pc_host->unimplemented("BIOS LZ77UnCompReadByCallbackWrite16bit");
}

void dos_bios_unused_rl_callback(void) {
    pc_host->unimplemented("BIOS RLUnCompReadByCallbackWrite16bit");
}

void dos_bios_unused_huff(void) {
    pc_host->unimplemented("BIOS HuffUnCompReadByCallback");
}

// The cache: the host's DMA and display read memory directly, so only the instruction cache matters, for code
// written to memory (overlays). DoS invalidates it before loading code, and flushes the data cache after, so both clear
// the instruction cache over the range
void dos_ic_invalidate_range(void *start, u32 size) {
    dos_clear_code_cache((u32)(PcAddress)start, (u32)(PcAddress)start + size);
}

void dos_dc_flush_range(void *start, u32 size) {
    // An overlay just loaded (FS_StartOverlay), before any of its code runs
    if (dos_is_overlay((u32)(PcAddress)start, size)) {
        dos_redirect_gx_ports((u32)(PcAddress)start, (u32)(PcAddress)start + size);
    }
    dos_clear_code_cache((u32)(PcAddress)start, (u32)(PcAddress)start + size);
}

void dos_ic_invalidate_all(void) {
    dos_clear_code_cache(0x01ff8000u, 0x02000000u);
    dos_clear_code_cache(0x02000000u, 0x02400000u);
}

void dos_cache_nothing(void) {
}

// The GBA slot: CTRDG_Init asks the ARM7 for the cartridge's header and waits (PXI tag CTRDG), which NitroSDK-PC's
// ARM7 has no service for. There is no cartridge, which is what the SDK's queries say when init never filled the
// module info, so init does nothing
void dos_ctrdg_init(void) {
}

// OS_Terminate: the game stops itself on an error it found; which code called it says what failed
void OS_Terminate(void);

void dos_os_terminate(void) {
    static char line[64];
    unsigned int from = (unsigned int)(PcAddress)__builtin_return_address(0);
    const char *hex = "0123456789abcdef";
    char *p = line;
    for (const char *s = "dos: OS_Terminate called from 0x"; *s;) {
        *p++ = *s++;
    }
    for (int i = 28; i >= 0; i -= 4) {
        *p++ = hex[(from >> i) & 15];
    }
    *p = 0;
    pc_host->log(line);
    OS_Terminate();
}

// CP15's protection region 1 as NitroSDK sets it at start: main RAM, 4 MiB, enabled. Games read it to widen it on a
// development unit; the module's memory map has no regions, and the SDK layer's setters do nothing
unsigned int dos_os_get_protection_region1(void) {
    return 0x0200002bu;
}

// The GBA slot's queries: its header is never read (nothing is mapped at 0x08000000), so the module info stays as
// zero, the SDK's answer for an empty slot
unsigned int dos_ctrdg_none(void) {
    return 0;
}

// DoS's SDK 2.0 backup requests, one function per request with the request fixed: (backup offset, memory, length,
// callback, callback argument, async), the offset first in both (its callers at 0x0200fcc8 and 0x02011db8). The read
// sends READ_BACKUP; the write sends PROGRAM_BACKUP then VERIFY_BACKUP for each 256-byte chunk (PXI commands 8 and 9 in
// func_020685b0). Both go to the SDK layer's request, which works on the host's backup file
typedef void (*DosCardCallback)(void *arg);
int CARDi_RequestStreamCommand(u32 src, u32 dst, u32 len, DosCardCallback callback, void *arg, int async, int request,
                               int retries, int mode);

enum { DOS_CARD_REQ_READ_BACKUP = 6, DOS_CARD_REQ_PROGRAM_BACKUP = 8 };
enum { DOS_CARD_MODE_RECV = 0, DOS_CARD_MODE_SEND_VERIFY = 2 };

int dos_card_read_backup(u32 offset, u32 memory, u32 len, DosCardCallback callback, void *arg, int async) {
    return CARDi_RequestStreamCommand(offset, memory, len, callback, arg, async, DOS_CARD_REQ_READ_BACKUP, 1,
                                      DOS_CARD_MODE_RECV);
}

int dos_card_program_backup(u32 offset, u32 memory, u32 len, DosCardCallback callback, void *arg, int async) {
    return CARDi_RequestStreamCommand(memory, offset, len, callback, arg, async, DOS_CARD_REQ_PROGRAM_BACKUP, 10,
                                      DOS_CARD_MODE_SEND_VERIFY);
}

// The four functions through which the game's SDK starts a DMA channel (ITCM, 0x01ffe25c-0x01ffe3b7): source,
// destination, then the control word. The DS runs the transfer as the last store lands. The host sees the stores of
// the game's ARM code only at its next register access, here when the function turns interrupts back on: by then the
// SDK's own dummy transfer (a word from 0 to 0, put on channel 0 after each real one) had taken the real one's place.
// So the transfer is done here, before returning
#define DMA_REG(no, i) (*(volatile u32 *)(0x040000b0u + 12 * (no) + 4 * (i)))
#define DMA_ENABLE 0x80000000u
#define DMA_IRQ 0x40000000u
#define DMA_START_MODE 0x38000000u
#define DMA_REPEAT 0x02000000u
#define DMA_32BIT 0x04000000u

// The whole range lies in main RAM, or in palette, VRAM or OAM short of their mirrors
static int DmaMemory(u32 address, u32 size) {
    const u32 end = address + size;
    return (address >= 0x02000000u && end <= 0x02800000u) || (address >= 0x05000000u && end <= 0x05000800u) ||
           (address >= 0x06000000u && end <= 0x068a4000u) || (address >= 0x07000000u && end <= 0x07000800u);
}

static void StartDma(u32 no, u32 src, u32 dest, u32 ctrl) {
    const u32 units = ctrl & 0x1fffffu, unit = (ctrl & DMA_32BIT) ? 4 : 2, size = units * unit;
    const u32 srcFixed = ((ctrl >> 23) & 3) == 2;

    DMA_REG(no, 0) = src;
    DMA_REG(no, 1) = dest;
    if ((ctrl & DMA_ENABLE) && !(ctrl & (DMA_IRQ | DMA_START_MODE | DMA_REPEAT)) && units != 0 &&
        ((ctrl >> 21) & 3) == 0 && (srcFixed || ((ctrl >> 23) & 3) == 0) && !((src | dest) & (unit - 1)) &&
        DmaMemory(src, srcFixed ? unit : size) && DmaMemory(dest, size)) {
        if (unit == 4) {
            const volatile u32 *from = (const volatile u32 *)src;
            volatile u32 *to = (volatile u32 *)dest;
            for (u32 i = 0; i < units; i++) {
                to[i] = srcFixed ? *from : from[i];
            }
        } else {
            const volatile u16 *from = (const volatile u16 *)src;
            volatile u16 *to = (volatile u16 *)dest;
            for (u32 i = 0; i < units; i++) {
                to[i] = srcFixed ? *from : from[i];
            }
        }
        DMA_REG(no, 2) = ctrl & ~DMA_ENABLE;
        return;
    }
    DMA_REG(no, 2) = ctrl;
    (void)pc_host->hw_reg(0x040000b8u + 12 * no); // the host runs what is due
}

void dos_dma_set_params(u32 no, u32 src, u32 dest, u32 ctrl) {
    StartDma(no, src, dest, ctrl);
}

// SDK 2.0's WM_StartConnect, which SDK 4.2 made a macro for WM_StartConnectEx with no SSID, power saving on and open
// authentication. The SDK layer's radio has nobody in range, so it answers that the connection failed
int WM_StartConnectEx(void (*callback)(void *), const void *info, const unsigned char *ssid, int powerSave,
                      unsigned short authMode);
int dos_wm_start_connect(void (*callback)(void *), const void *info) {
    return WM_StartConnectEx(callback, info, 0, 1, 0);
}

// WM_ReadStatus at SDK 2.0's size of WMStatus (0x7B8 bytes, the game's own copies that much). The layer's status is
// SDK 4.2's, larger, and copied whole it overran the buffer that the game's wireless shutdown keeps on its stack. The
// game reads the state, the first field, which both have in the same place
const void *WMi_GetStatusAddress(void);
int dos_wm_read_status(void *status) {
    if (status == 0) {
        return 6; // WM_ERRCODE_INVALID_PARAM
    }
    const unsigned char *from = WMi_GetStatusAddress();
    for (unsigned int i = 0; i < 0x7b8u; i++) {
        ((unsigned char *)status)[i] = from[i];
    }
    return 0;
}
