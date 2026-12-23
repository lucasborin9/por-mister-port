// dos-mister: the DS's two 2D engines drawn by a fixed-function OpenGL 1.x GPU (Pinedra on the MiSTer).
// See gpu2d_gl.c. It shares the GL context and loader of the 3D renderer (port/gl3d/gpu3d_gl.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

// One engine's state for some lines of a frame. The memory is read in place, and compared with what it was when last
// drawn from: nothing has to be told what changed.
typedef struct G2glEngine {
    const uint8_t *bg;     // BG VRAM as the engine addresses it (A: 512 KiB, B: 128 KiB)
    uint32_t bgSize;
    const uint8_t *obj;    // OBJ VRAM (A: 256 KiB, B: 128 KiB)
    uint32_t objSize;
    const uint8_t *bgExt;  // 32 KiB: BG extended palette slots 0-3
    const uint8_t *objExt; // 8 KiB: OBJ extended palette
    const uint8_t *pal;    // 1 KiB: BG palette, then OBJ palette
    const uint8_t *oam;    // 1 KiB
    uint32_t dispcnt;
    uint16_t bgcnt[4], bgx[4], bgy[4];
    uint16_t bldcnt, bldalpha, masterBright;
    uint16_t winh[2], winv[2], winin, winout;
    uint16_t mosaic;
    uint8_t evy;
} G2glEngine;

// Where a DS screen goes in the window, in pixels from the top left, at any scale
typedef struct G2glRect {
    float x, y, w, h;
} G2glRect;

// The 3D layer, drawn into the same framebuffer over `rect` (the whole screen's place), only inside the scissor
// box (window pixels from the bottom left, as glScissor takes them). shift: BG0's horizontal scroll
typedef void (*G2glDraw3d)(void *ctx, const G2glRect *rect, const int scissor[4], int shift);

typedef struct G2glStats {
    unsigned long long frames, tileDecodes, pageUploads, spriteDecodes, sprites, draws, unsupported;
    double decodeSeconds; // decoding and uploading tiles and sprites
} G2glStats;
extern G2glStats g_g2gl_stats;

// After the GL context is open. Returns 0 when the GL calls it needs are missing.
int g2gl_init(void);
// Why this state can't be drawn here (the first reason found), or NULL when it can
const char *g2gl_unsupported(int engine, const G2glEngine *e);
// Draws lines y0 to y1 - 1 of an engine's screen. Call with y0 = 0 first in each frame.
void g2gl_draw(int engine, const G2glEngine *e, const G2glRect *rect, int y0, int y1, G2glDraw3d draw3d, void *ctx);
// A whole screen from a picture: 256 x 192 of the DS's 15-bit colours (the VRAM display), or RGBA bytes
void g2gl_draw_bitmap(int slot, const uint16_t *pixels, uint16_t masterBright, const G2glRect *rect);
void g2gl_draw_picture(int slot, const uint32_t *pixels, const G2glRect *rect);
// A screen of one grey
void g2gl_draw_blank(float gray, const G2glRect *rect);
// Re-decode every tile on each draw (the worst case)
void g2gl_set_always_decode(int on);
