// dos-mister: what the two 2D engines were set to on each line of a frame, for the GPU to draw the frame from, and
// the recorder that keeps whole frames for tools/gpuframe. See frame_state.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DOS_FRAME_REGS 0x58 // the registers of an engine kept, from DISPCNT to BLDY

typedef struct DosFrameBand {
    int line; // the first line drawn with these registers; the band goes on to the next one's, or to line 192
    uint32_t regs[2][DOS_FRAME_REGS / 4];
    uint16_t bright[2]; // MASTER_BRIGHT
} DosFrameBand;

typedef struct DosFrame {
    uint32_t number;
    uint16_t powcnt;
    int bands;
    DosFrameBand band[192];
} DosFrame;
extern DosFrame g_dos_frame;

// From the host's lcd.c: a frame's first line is about to be drawn, a line is, and the last one was
void dos_frame_start(void);
void dos_frame_line(int y);
void dos_frame_end(const uint32_t *software);
// Whether this frame is recorded, so that it has to be drawn in software
bool dos_frame_recorded(void);
// The registers as they are now, as a band that starts at line y
void dos_frame_read_band(DosFrameBand *band, int y);

// Recorded frames (DOS_FRAME_DUMP): each is a header, its bands, VRAM (0xA4000 bytes, the banks in order), palettes,
// OAM, the 3D registers 0x04000060-0x61 and 0x04000330-0x3BF, its polygons, and the software picture
#define DOS_FRAME_MAGIC 0x46534F44u // "DOSF"
#define DOS_FRAME_VRAM 0xA4000u
typedef struct DosFrameHeader {
    uint32_t magic, number, bands, polygons;
    uint16_t powcnt, disp3dcnt;
    uint8_t vramcnt[10];
    uint8_t manualSort, wBuffer;
    uint8_t regs3d[0x90];
} DosFrameHeader;
