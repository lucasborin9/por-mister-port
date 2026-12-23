// dos-mister: the 2D engines' registers, line by line.
//
// The GPU draws a frame once its last line has passed (gpu_frame.c), so what the game changed between lines has to be
// kept: the frame is cut into bands of lines drawn with the same registers.
//
// Environment, for tests:
//   DOS_FRAME_STATS=1        counts the frames that use each feature of the 2D and 3D engines, every 600 frames
//   DOS_FRAME_DUMP=<file>    records whole frames for tools/gpuframe (they hold game data: never in the repository)
//   DOS_FRAME_DUMP_EVERY=<n>, DOS_FRAME_DUMP_RUN=<n>   every n frames (60), n frames in a row (2)
//   DOS_FRAME_DUMP_FROM=<n>  from frame n on. With the GPU drawing, only the recorded frames are drawn in software
#include "frame_state.h"

#include "gpu3d_internal.h"
#include "gpu_frame.h"
#include "vram.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IO8(a) (*(volatile uint8_t *)(uintptr_t)(a))
#define IO16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define IO32(a) (*(volatile uint32_t *)(uintptr_t)(a))

void dos_nsp_mister_draw(const uint32_t *software); // nsp_mister.c

DosFrame g_dos_frame;

static int sStats = -1;
static FILE *sDump;
static int sEvery = 60, sRun = 2;
static uint8_t sPalette[0x800], sOam[0x800];
static bool sPaletteMoved, sOamMoved;

static int sFrom;

static void Setup(void) {
    const char *v = getenv("DOS_FRAME_STATS");
    sStats = v && *v == '1';
    if ((v = getenv("DOS_FRAME_DUMP")) && *v) {
        sDump = fopen(v, "wb");
    }
    if ((v = getenv("DOS_FRAME_DUMP_EVERY")) && atoi(v) > 0) {
        sEvery = atoi(v);
    }
    if ((v = getenv("DOS_FRAME_DUMP_FROM")) && atoi(v) > 0) {
        sFrom = atoi(v);
    }
    if ((v = getenv("DOS_FRAME_DUMP_RUN")) && atoi(v) > 0) {
        sRun = atoi(v);
    }
}

bool dos_frame_recorded(void) {
    return sDump != NULL && g_dos_frame.number >= (uint32_t)sFrom &&
           g_dos_frame.number % (uint32_t)sEvery < (uint32_t)sRun;
}

void dos_frame_start(void) {
    if (sStats < 0) {
        Setup();
    }
    g_dos_frame.number++;
    g_dos_frame.bands = 0;
    g_dos_frame.powcnt = IO16(0x04000304);
    if (sStats) {
        memcpy(sPalette, (void *)0x05000000, sizeof sPalette);
        memcpy(sOam, (void *)0x07000000, sizeof sOam);
        sPaletteMoved = sOamMoved = false;
    }
    dos_gpu_frame_plan();
}

void dos_frame_read_band(DosFrameBand *b, int y) {
    b->line = y;
    for (int e = 0; e < 2; e++) {
        const volatile uint32_t *regs = (const volatile uint32_t *)(uintptr_t)(0x04000000u + 0x1000u * (unsigned)e);
        for (int i = 0; i < DOS_FRAME_REGS / 4; i++) {
            b->regs[e][i] = regs[i];
        }
        // DISPSTAT and VCOUNT sit beside DISPCNT and move by themselves
        b->regs[e][1] = 0;
        b->bright[e] = IO16(0x0400006c + 0x1000 * e);
    }
}

void dos_frame_line(int y) {
    DosFrame *f = &g_dos_frame;
    DosFrameBand *b = &f->band[f->bands];
    dos_frame_read_band(b, y);
    if (f->bands == 0 || memcmp(b->regs, b[-1].regs, sizeof b->regs) != 0 ||
        memcmp(b->bright, b[-1].bright, sizeof b->bright) != 0) {
        f->bands++;
    }
    if (sStats) {
        sPaletteMoved |= memcmp(sPalette, (void *)0x05000000, sizeof sPalette) != 0;
        sOamMoved |= memcmp(sOam, (void *)0x07000000, sizeof sOam) != 0;
    }
}

// ---- What the frames use ---------------------------------------------------------------------------------------
enum {
    F_OFF, F_VRAM_DISPLAY, F_FIFO_DISPLAY, F_CAPTURE, F_AFFINE, F_EXTENDED, F_BIG_BITMAP, F_WIN0, F_WIN1, F_WINOBJ,
    F_MOSAIC_BG, F_MOSAIC_OBJ, F_ALPHA, F_ALPHA_SUM, F_SECOND, F_LIGHTEN, F_DARKEN, F_FADE_PART, F_EXTPAL_BG,
    F_EXTPAL_OBJ, F_BG256, F_OBJ_BITMAP, F_OBJ_WINDOW, F_OBJ_SEMI, F_OBJ_AFFINE, F_OBJ_256, F_OBJ_2D, F_3D,
    F_3D_SCROLL, F_BRIGHT, F_COUNT
};
static const char *const kNames[F_COUNT] = {
    "display off", "VRAM display", "FIFO display", "capture", "affine BG", "extended BG", "large bitmap", "window 0",
    "window 1", "OBJ window", "BG mosaic", "OBJ mosaic", "alpha blend", "EVA+EVB not 16", "second target partial",
    "lighten", "darken", "fade of some layers", "BG ext palette", "OBJ ext palette", "BG 256 colours", "bitmap OBJ",
    "window OBJ", "semi OBJ", "affine OBJ", "256-colour OBJ", "2D OBJ mapping", "3D layer", "3D layer scrolled",
    "master brightness"};
static unsigned long long sSeen[2][F_COUNT];
static unsigned long long sFrames, sBands[6], sPaletteMid, sOamMid, sShadow, sToon, sEdge, sFog, sClearOpaque;
static int sFirst[2][F_COUNT];

static void Count(void) {
    const DosFrame *f = &g_dos_frame;
    for (int e = 0; e < 2; e++) {
        bool seen[F_COUNT] = {false};
        for (int n = 0; n < f->bands; n++) {
            const uint32_t *r = f->band[n].regs[e];
            const uint16_t *h = (const uint16_t *)r;
            const uint32_t d = r[0];
            const int mode = d & 7, display = (d >> 16) & (e == 0 ? 3 : 1);
            const uint32_t on = (d >> 8) & 31;
            if (!(f->powcnt & (e == 0 ? 2 : 0x200)) || display == 0) {
                seen[F_OFF] = true;
                continue;
            }
            seen[F_VRAM_DISPLAY] |= display == 2;
            seen[F_FIFO_DISPLAY] |= display == 3;
            seen[F_BRIGHT] |= (f->band[n].bright[e] >> 14) != 0 && (f->band[n].bright[e] & 31) != 0;
            for (int bg = 0; bg < 4; bg++) {
                const uint16_t cnt = h[4 + bg];
                if (!(on & (1u << bg))) {
                    continue;
                }
                if (bg == 0 && e == 0 && (d & 8)) {
                    seen[F_3D] = true;
                    seen[F_3D_SCROLL] |= (h[8] & 511) != 0;
                    continue;
                }
                static const char kind[8][5] = {"tttt", "ttta", "ttaa", "ttte", "ttae", "ttee", "--b-", "----"};
                const char k = kind[mode][bg];
                seen[F_AFFINE] |= k == 'a';
                seen[F_EXTENDED] |= k == 'e';
                seen[F_BIG_BITMAP] |= k == 'b';
                seen[F_BG256] |= k == 't' && (cnt & 0x80);
                seen[F_EXTPAL_BG] |= (cnt & 0x80) && (d & (1u << 30));
                seen[F_MOSAIC_BG] |= (cnt & 0x40) && (h[0x4c / 2] & 0xff);
            }
            seen[F_WIN0] |= (d & 0x2000) != 0;
            seen[F_WIN1] |= (d & 0x4000) != 0;
            seen[F_WINOBJ] |= (d & 0x8000) != 0 && (on & 16);
            const uint16_t bld = h[0x50 / 2], alpha = h[0x52 / 2];
            const int effect = (bld >> 6) & 3, evy = h[0x54 / 2] & 31;
            const int eva = alpha & 31, evb = (alpha >> 8) & 31;
            bool semi = false;
            if (on & 16) {
                const uint16_t *oam = (const uint16_t *)(uintptr_t)(0x07000000 + 0x400 * e);
                for (int i = 0; i < 128; i++) {
                    const uint16_t a0 = oam[i * 4], y = a0 & 0xff;
                    if ((a0 & 0x300) == 0x200 || (y >= 192 && y < 192 + 1)) {
                        continue;
                    }
                    const int k = (a0 >> 10) & 3;
                    seen[F_OBJ_BITMAP] |= k == 3;
                    seen[F_OBJ_WINDOW] |= k == 2 && (d & 0x8000);
                    semi |= k == 1;
                    seen[F_OBJ_AFFINE] |= (a0 & 0x100) != 0;
                    seen[F_OBJ_256] |= k < 3 && (a0 & 0x2000);
                    seen[F_EXTPAL_OBJ] |= k < 3 && (a0 & 0x2000) && (d & (1u << 31));
                    seen[F_MOSAIC_OBJ] |= (a0 & 0x1000) && (h[0x4c / 2] >> 8);
                }
                seen[F_OBJ_2D] |= !(d & 0x10);
                seen[F_OBJ_SEMI] |= semi;
            }
            const uint32_t all = on | 0x20;
            if ((effect == 1 && (bld & all)) || semi) {
                seen[F_ALPHA] = true;
                seen[F_ALPHA_SUM] |= eva + evb != 16;
                seen[F_SECOND] |= ((bld >> 8) & all & ~(semi ? 0u : bld)) != (all & ~(semi ? 0u : bld));
            }
            if (effect >= 2 && evy && (bld & all)) {
                seen[effect == 2 ? F_LIGHTEN : F_DARKEN] = true;
                seen[F_FADE_PART] |= (bld & all) != all;
            }
        }
        if (e == 0) {
            seen[F_CAPTURE] = (IO32(0x04000064) >> 31) != 0;
        }
        for (int i = 0; i < F_COUNT; i++) {
            if (seen[i] && sSeen[e][i]++ == 0) {
                sFirst[e][i] = (int)f->number;
            }
        }
    }
    sFrames++;
    sBands[f->bands <= 1 ? 0 : f->bands <= 2 ? 1 : f->bands <= 4 ? 2 : f->bands <= 16 ? 3 : f->bands <= 64 ? 4 : 5]++;
    sPaletteMid += sPaletteMoved;
    sOamMid += sOamMoved;
    const uint16_t cnt = IO16(0x04000060);
    bool shadow = false, toon = false;
    for (int i = 0; i < pc_gpu3d_rendered->count; i++) {
        const int mode = (pc_gpu3d_rendered->polygons[i].attr >> 4) & 3;
        toon |= mode == 2;
        shadow |= mode == 3;
    }
    sShadow += shadow;
    sToon += toon;
    sEdge += (cnt & 0x20) != 0 && pc_gpu3d_rendered->count > 0;
    sFog += (cnt & 0x80) != 0 && pc_gpu3d_rendered->count > 0;
    sClearOpaque += ((IO32(0x04000350) >> 16) & 31) != 0 && pc_gpu3d_rendered->count > 0;
    if (sFrames % 600 != 0) {
        return;
    }
    fprintf(stderr, "[frames] %llu: bands 1:%llu 2:%llu 3-4:%llu 5-16:%llu 17-64:%llu more:%llu; palette moves %llu, "
                    "OAM moves %llu; 3D shadow %llu toon %llu edges %llu fog %llu opaque clear %llu\n",
            sFrames, sBands[0], sBands[1], sBands[2], sBands[3], sBands[4], sBands[5], sPaletteMid, sOamMid, sShadow,
            sToon, sEdge, sFog, sClearOpaque);
    for (int i = 0; i < F_COUNT; i++) {
        if (sSeen[0][i] || sSeen[1][i]) {
            fprintf(stderr, "[frames]   %-22s A %5llu (from %d)  B %5llu (from %d)\n", kNames[i], sSeen[0][i],
                    sFirst[0][i], sSeen[1][i], sFirst[1][i]);
        }
    }
}

// ---- Recording -------------------------------------------------------------------------------------------------
static void Record(const uint32_t *software) {
    const DosFrame *f = &g_dos_frame;
    const Gpu3dPolygonList *list = pc_gpu3d_rendered;
    DosFrameHeader h = {DOS_FRAME_MAGIC, f->number, (uint32_t)f->bands, (uint32_t)list->count, f->powcnt,
                        IO16(0x04000060)};
    for (int i = 0; i < 10; i++) {
        h.vramcnt[i] = i == 7 ? 0 : IO8(0x04000240 + i);
    }
    h.manualSort = list->manualSort;
    h.wBuffer = list->wBuffer;
    for (int i = 0; i < 0x90; i += 2) {
        uint16_t v = IO16(0x04000330 + i);
        memcpy(h.regs3d + i, &v, 2);
    }
    fwrite(&h, sizeof h, 1, sDump);
    fwrite(f->band, sizeof f->band[0], (size_t)f->bands, sDump);
    fwrite(pc_vram_bank(PC_VRAM_A), 1, DOS_FRAME_VRAM, sDump);
    fwrite((void *)0x05000000, 1, 0x800, sDump);
    fwrite((void *)0x07000000, 1, 0x800, sDump);
    fwrite(list->polygons, sizeof list->polygons[0], (size_t)list->count, sDump);
    fwrite(software, 4, 256 * 384, sDump);
    fflush(sDump);
}

void dos_frame_end(const uint32_t *software) {
    if (sStats) {
        Count();
    }
    if (dos_frame_recorded()) {
        Record(software);
    }
    dos_nsp_mister_draw(software);
}
