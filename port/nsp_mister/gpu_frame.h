// dos-mister: whole DS frames drawn by the GPU. See gpu_frame.c.
#pragma once
#include "gpu2d_gl.h"

#include <stdbool.h>
#include <stdint.h>

struct Gpu3dRenderer;

// Where each DS screen (0 top, 1 bottom) goes, in drawing order
typedef struct DosPlace {
    int screen;
    G2glRect rect;
} DosPlace;

typedef struct DosGpuTimes {
    unsigned long long frames, software[2]; // frames drawn; those where engine A's, engine B's screen was software
    double draw2d, draw3d;                  // seconds of the drawing thread
    double plan, take;                      // seconds of the game's thread
    const char *reason[2];                  // why a screen was last drawn in software
} DosGpuTimes;
extern DosGpuTimes g_dos_gpu_times;

// Starts both GL renderers in the context that proc's calls belong to, or in one of their own when it is NULL, and
// gives the 3D engine's renderer for the host. NULL when it can't
const struct Gpu3dRenderer *dos_gpu_frame_open(void *(*proc)(const char *name));
// At a frame's first line: decides which engines the GPU draws
void dos_gpu_frame_plan(void);
// Whether an engine's lines need no drawing by the CPU in this frame
bool dos_gpu_frame_has(int engine);
// After the last line: takes what the frame's drawing needs. software: both screens as the host draws them, for the
// engines it did. True when dos_gpu_frame_run can draw it while the game goes on, until pc_vram_texture_guard
bool dos_gpu_frame_take(const DosPlace *places, int count, const uint32_t *software);
// Draws the frame taken. Called by one thread, all OpenGL calls after the start being its own
void dos_gpu_frame_run(void);
// Both, one after the other
void dos_gpu_frame_draw(const DosPlace *places, int count, const uint32_t *software);
