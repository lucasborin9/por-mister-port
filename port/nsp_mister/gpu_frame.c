// dos-mister: whole DS frames drawn by the GPU, in place of the host's software 2D and 3D engines (M6).
//
// The host still runs the LCD line by line, for its interrupts and DMA. frame_state.c keeps the 2D registers of each
// line; after the last one, both screens are drawn here from those registers and from the memory as it is then
// (dos_gpu_frame_take), by dos_gpu_frame_run, which on the MiSTer runs on the second core meanwhile: the
// 2D engines by port/gl2d, the 3D engine's polygons at BG0's place by port/gl3d.
//
// A screen that uses something the GPU path doesn't draw (g2gl_unsupported, display capture, too many register
// changes down the screen) is drawn by the host in software, 3D layer included, and shown as a picture. That is
// decided at the frame's first line; what only shows further down makes the next frames software.
// DOS_GPU_SOFTWARE=A, B or AB keeps those engines in software, for tests.
#include "gpu_frame.h"

#include "frame_state.h"
#include "gpu3d_internal.h"
#include "vram.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void dos_gl_adopt(void *(*proc)(const char *));
void dos_gl_frame_start(void);
// The MiSTer's border (port/mister/mister_present.c), over the big screen and under the small one; absent in the PC
// tools
__attribute__((weak)) void dos_mister_border(void);
void dos_gl3d_set_composite(int on);
void dos_gl3d_set_view(float x, float y, float kx, float ky, const int box[4]);
void dos_gl3d_draw(const Gpu3dPolygonList *list);
void dos_gl3d_hold(const Gpu3dPolygonList *list);

#define IO16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define IO32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define MAX_BANDS 8

DosGpuTimes g_dos_gpu_times;
static bool sOpen;
static bool sSoftware[2];
static const char *sLate[2]; // found after the first line of the last frame
static const Gpu3dRenderer *sSoft;
static const char *sForced;

static double Now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

// ---- The 3D renderer the host sees -----------------------------------------------------------------------------
// The GPU draws the polygons with the 2D layers, in dos_gpu_frame_draw. For a frame where engine A is software, the
// software renderer draws them at the frame's first line (the list stays the same until the next vblank).
static void Render(const Gpu3dPolygonList *list) { (void)list; }
static void Finish(void) {}
static const uint32_t *Line(int y) { return sSoft->line(y); }
static const Gpu3dRenderer sRenderer = {Render, Render, Finish, Line};

const Gpu3dRenderer *dos_gpu_frame_open(void *(*proc)(const char *name)) {
    if (proc != NULL) {
        dos_gl_adopt(proc);
    }
    if (pc_gpu3d_gl_init() == NULL || !g2gl_init() || (sSoft = pc_gpu3d_software_init()) == NULL) {
        return NULL;
    }
    dos_gl3d_set_composite(1);
    sForced = getenv("DOS_GPU_SOFTWARE");
    sOpen = true;
    return &sRenderer;
}

bool dos_gpu_frame_has(int engine) { return sOpen && !sSoftware[engine]; }

// ---- A frame to draw -------------------------------------------------------------------------------------------
// Everything a frame's drawing needs, taken after its last line, so that it can be drawn on another thread while the
// game goes on (nsp_mister.c): the registers, the 2D engines' memory as copies, the polygons (the host keeps a list
// untouched for a frame more), the 3D engine's registers and palettes (dos_gl3d_hold). The textures alone stay in
// place: before the game can write to them, the host has to map their bank, and waits for the drawing first
static struct {
    DosFrame frame;
    DosPlace places[2];
    int count;
    bool software[2];
    const uint32_t *picture;
    const Gpu3dPolygonList *list;
} sJob;
// BG and OBJ memory of the two engines, each as large as the CPU sees it, then palettes and OAM
static uint8_t sBgA[0x80000], sObjA[0x40000], sBgB[0x20000], sObjB[0x20000], sPalettes[0x800], sOam[0x800];
static uint8_t *const sMem[2][2] = {{sBgA, sObjA}, {sBgB, sObjB}};
static const uint32_t kMemSize[2][2] = {{sizeof sBgA, sizeof sObjA}, {sizeof sBgB, sizeof sObjB}};

static void CopyMemory(void) {
    static uint32_t held[PC_VRAM_BANK_COUNT]; // where each bank's copy lies; 0 for a bank the 2D engines don't see
    uint32_t now[PC_VRAM_BANK_COUNT];
    for (int bank = 0; bank < PC_VRAM_BANK_COUNT; bank++) {
        const uint32_t at = (uint32_t)pc_vram_bank_address((PcVramBank)bank);
        now[bank] = at < 0x06800000u ? at : 0;
    }
    if (memcmp(now, held, sizeof now) != 0) {
        for (int i = 0; i < 4; i++) {
            memset(sMem[i >> 1][i & 1], 0, kMemSize[i >> 1][i & 1]);
        }
        memcpy(held, now, sizeof now);
    }
    for (int bank = 0; bank < PC_VRAM_BANK_COUNT; bank++) {
        if (now[bank] != 0) {
            // 0x06000000 BG A, 0x06200000 BG B, 0x06400000 OBJ A, 0x06600000 OBJ B
            const int engine = (now[bank] >> 21) & 1, obj = (now[bank] >> 22) & 1;
            const uint32_t offset = now[bank] & 0x1fffffu, size = pc_vram_bank_size((PcVramBank)bank);
            if (offset + size <= kMemSize[engine][obj]) {
                memcpy(sMem[engine][obj] + offset, pc_vram_bank((PcVramBank)bank), size);
            }
        }
    }
    memcpy(sPalettes, (const void *)(uintptr_t)0x05000000, sizeof sPalettes);
    memcpy(sOam, (const void *)(uintptr_t)0x07000000, sizeof sOam);
}

// ---- An engine's registers and memory --------------------------------------------------------------------------
static uint8_t sBgExt[2][0x8000], sObjExt[2][0x2000];

// The extended palettes, out of the CPU's sight in the banks that VRAMCNT gives them. In place when one bank has all
// four slots, else put together
static const uint8_t *BgExt(int engine) {
    const PcVramBank whole = engine == 0 ? PC_VRAM_E : PC_VRAM_H;
    if ((pc_vram_bank_cnt(whole) & 0x87) == (engine == 0 ? 0x84 : 0x82)) {
        return pc_vram_bank(whole);
    }
    memset(sBgExt[engine], 0, sizeof sBgExt[engine]);
    for (PcVramBank bank = PC_VRAM_F; engine == 0 && bank <= PC_VRAM_G; bank++) {
        const uint8_t cnt = pc_vram_bank_cnt(bank);
        if ((cnt & 0x87) == 0x84) {
            memcpy(sBgExt[0] + ((cnt >> 3) & 1) * 0x4000, pc_vram_bank(bank), 0x4000);
        }
    }
    return sBgExt[engine];
}

static const uint8_t *ObjExt(int engine) {
    for (PcVramBank bank = PC_VRAM_F; engine == 0 && bank <= PC_VRAM_G; bank++) {
        if ((pc_vram_bank_cnt(bank) & 0x87) == 0x85) {
            return pc_vram_bank(bank);
        }
    }
    if (engine == 1 && (pc_vram_bank_cnt(PC_VRAM_I) & 0x87) == 0x83) {
        return pc_vram_bank(PC_VRAM_I);
    }
    return sObjExt[engine];
}

static void StateOf(int engine, const DosFrameBand *band, G2glEngine *e) {
    const uint32_t *r = band->regs[engine];
    memset(e, 0, sizeof *e);
    e->bg = sMem[engine][0];
    e->bgSize = kMemSize[engine][0];
    e->obj = sMem[engine][1];
    e->objSize = kMemSize[engine][1];
    e->pal = sPalettes + engine * 0x400;
    e->oam = sOam + engine * 0x400;
    e->dispcnt = r[0];
    e->bgExt = (r[0] & (1u << 30)) ? BgExt(engine) : sBgExt[engine];
    e->objExt = (r[0] & (1u << 31)) ? ObjExt(engine) : sObjExt[engine];
    for (int bg = 0; bg < 4; bg++) {
        e->bgcnt[bg] = (uint16_t)(r[2 + bg / 2] >> (16 * (bg & 1)));
        e->bgx[bg] = (uint16_t)r[4 + bg];
        e->bgy[bg] = (uint16_t)(r[4 + bg] >> 16);
    }
    for (int w = 0; w < 2; w++) {
        e->winh[w] = (uint16_t)(r[0x40 / 4] >> (16 * w));
        e->winv[w] = (uint16_t)(r[0x44 / 4] >> (16 * w));
    }
    e->winin = (uint16_t)r[0x48 / 4];
    e->winout = (uint16_t)(r[0x48 / 4] >> 16);
    e->mosaic = (uint16_t)r[0x4c / 4];
    e->bldcnt = (uint16_t)r[0x50 / 4];
    e->bldalpha = (uint16_t)(r[0x50 / 4] >> 16);
    e->evy = (uint8_t)(r[0x54 / 4] & 31);
    e->masterBright = band->bright[engine];
}

static bool EngineOn(const DosFrame *f, int engine) {
    return (f->powcnt & 1) && (f->powcnt & (engine == 0 ? 2 : 0x200));
}

// ---- A frame ---------------------------------------------------------------------------------------------------
void dos_gpu_frame_plan(void) {
    if (!sOpen) {
        return;
    }
    const double t0 = Now();
    pc_vram_sync();
    DosFrameBand first;
    dos_frame_read_band(&first, 0);
    for (int engine = 0; engine < 2; engine++) {
        const char *why = NULL;
        if (EngineOn(&g_dos_frame, engine)) {
            G2glEngine e;
            StateOf(engine, &first, &e);
            e.oam = (const uint8_t *)(uintptr_t)(0x07000000 + engine * 0x400); // as it is now
            why = g2gl_unsupported(engine, &e);
            if (why == NULL) {
                why = sLate[engine];
            }
            if (sForced != NULL && strchr(sForced, "AB"[engine]) != NULL) {
                why = "asked for";
            }
            if (engine == 0 && (IO32(0x04000064) >> 31)) {
                why = "display capture";
            }
        }
        sLate[engine] = NULL;
        sSoftware[engine] = why != NULL || dos_frame_recorded();
        if (why != NULL) {
            if (g_dos_gpu_times.reason[engine] != why) {
                fprintf(stderr, "[gpu] frame %u: engine %c in software: %s\n", g_dos_frame.number, "AB"[engine], why);
                g_dos_gpu_times.reason[engine] = why;
            }
            g_dos_gpu_times.software[engine]++;
        }
    }
    if (sSoftware[0]) {
        sSoft->render(pc_gpu3d_rendered);
        sSoft->finish();
    }
    g_dos_gpu_times.plan += Now() - t0;
}

static double s3d;

static void Draw3d(void *ctx, const G2glRect *rect, const int box[4], int shift) {
    (void)ctx;
    const double t0 = Now();
    const float kx = rect->w / 256.0f, ky = rect->h / 192.0f;
    dos_gl3d_set_view(rect->x - (float)shift * kx, rect->y, kx, ky, box);
    dos_gl3d_draw(sJob.list);
    s3d += Now() - t0;
}

static void DrawEngine(int engine, const G2glRect *rect) {
    const DosFrame *f = &sJob.frame;
    const uint32_t d = f->band[0].regs[engine][0];
    if (engine == 0 && ((d >> 16) & 3) == 2) {
        // The VRAM display: a bank's own picture (the game's film)
        const uint16_t *bank = (const uint16_t *)(const void *)pc_vram_bank((PcVramBank)((d >> 18) & 3));
        g2gl_draw_bitmap(engine, bank, f->band[0].bright[0], rect);
        return;
    }
    // Bands that differ only in the other engine's registers are drawn as one
    G2glEngine e;
    int from = 0;
    for (int b = 0, drawn = 0; b < f->bands; b++) {
        const DosFrameBand *band = &f->band[b], *next = band + 1;
        const bool last = b + 1 == f->bands;
        if (!last && memcmp(band->regs[engine], next->regs[engine], sizeof band->regs[engine]) == 0 &&
            band->bright[engine] == next->bright[engine]) {
            continue;
        }
        StateOf(engine, band, &e);
        if (b > 0 && sLate[engine] == NULL) {
            sLate[engine] = g2gl_unsupported(engine, &e);
        }
        if (++drawn > MAX_BANDS && !last) {
            sLate[engine] = "registers changed down the screen";
            continue;
        }
        const int to = last ? 192 : next->line;
        g2gl_draw(engine, &e, rect, from, to, Draw3d, NULL);
        from = to;
    }
}

bool dos_gpu_frame_take(const DosPlace *places, int count, const uint32_t *software) {
    const double t0 = Now();
    const DosFrame *f = &g_dos_frame;
    pc_vram_sync();
    memcpy(&sJob.frame, f, offsetof(DosFrame, band) + sizeof f->band[0] * (size_t)f->bands);
    memcpy(sJob.places, places, sizeof places[0] * (size_t)count);
    sJob.count = count;
    memcpy(sJob.software, sSoftware, sizeof sSoftware);
    sJob.picture = software;
    sJob.list = pc_gpu3d_rendered;
    CopyMemory();
    dos_gl3d_hold(sJob.list);
    // What stays in place without the host's guard: the software picture, the banks shown as a picture or holding
    // extended palettes
    bool alone = !sSoftware[0] && !sSoftware[1];
    for (int b = 0; b < f->bands; b++) {
        const uint32_t a = f->band[b].regs[0][0];
        alone = alone && ((a >> 16) & 3) < 2 && !((a | f->band[b].regs[1][0]) & 0xc0000000u);
    }
    g_dos_gpu_times.take += Now() - t0;
    return alone;
}

void dos_gpu_frame_run(void) {
    const double t0 = Now();
    s3d = 0;
    dos_gl_frame_start();
    const int screenA = (sJob.frame.powcnt & 0x8000) ? 0 : 1;
    for (int i = 0; i < sJob.count; i++) {
        const DosPlace *place = &sJob.places[i];
        const int engine = place->screen == screenA ? 0 : 1;
        if (sJob.software[engine]) {
            g2gl_draw_picture(engine, sJob.picture + place->screen * 256 * 192, &place->rect);
        } else if (!EngineOn(&sJob.frame, engine)) {
            g2gl_draw_blank(0.0f, &place->rect);
        } else {
            DrawEngine(engine, &place->rect);
        }
        if (i == 0 && dos_mister_border != NULL) {
            dos_mister_border();
        }
    }
    g_dos_gpu_times.frames++;
    g_dos_gpu_times.draw3d += s3d;
    g_dos_gpu_times.draw2d += Now() - t0 - s3d;
}

void dos_gpu_frame_draw(const DosPlace *places, int count, const uint32_t *software) {
    dos_gpu_frame_take(places, count, software);
    dos_gpu_frame_run();
}
