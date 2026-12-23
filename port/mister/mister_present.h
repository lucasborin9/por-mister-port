// dos-mister: the game's two screens on the MiSTer, through the Pinedra GPU (port/mister/mister_present.c).
#ifndef DOS_MISTER_PRESENT_H
#define DOS_MISTER_PRESENT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Whether the screens go to Pinedra: DOS_MISTER_PINEDRA=1 and its GPU opened (at the first call). Once it says no,
// it keeps saying no and the frontend presents as it always did.
bool dos_mister_present_active(void);

// Shows one frame of the two screens (ARGB8888, 192 rows each, WIDTH pixels a row) in the layout the environment
// asked for. False when the GPU is not there.
bool dos_mister_present(const uint32_t *top, int top_width, const uint32_t *bottom, int bottom_width);

// The same for a frame that the caller draws itself in the open GL context: dos_mister_begin reads the controller and
// says where the screens go now (0 top, 1 bottom; window pixels from the top left), in drawing order, and
// dos_mister_end shows what was drawn.
typedef struct DosMisterPlace {
    int screen;
    float x, y, w, h;
} DosMisterPlace;
int dos_mister_begin(DosMisterPlace places[2]);
void dos_mister_end(void);

// A GL entry point of the open driver (for port/mister/mister_3d.c).
void *dos_mister_gl_proc(const char *name);

// ---- The 3D layer on the GPU (port/mister/mister_3d.c) -----------------------------------------------------------
// Whether the 3D layer goes to the GPU: the presenter is on and DOS_MISTER_3D is not 0. While it says yes, the
// runtime captures each 3D frame here instead of rasterising it, and the 2D compositor splits engine A's lines
// around the 3D layer (below).
bool dos_mister_3d_active(void);

typedef struct DosMister3dVertex {
    float x, y; // DS screen pixels
    float z;    // depth 0..1
    float w;    // clip w, any positive scale within a polygon
    float s, t; // texels
    uint8_t r, g, b; // 0..31
} DosMister3dVertex;

typedef struct DosMister3dPolygon {
    uint32_t attr, texParam, palette;
    int count;
    bool translucent;
    DosMister3dVertex v[10];
} DosMister3dPolygon;

// One 3D frame, polygons in draw order. slot: the index of the 2D buffer the frame is shown with.
void dos_mister_3d_begin(int slot, uint32_t dispcnt, uint8_t alphaRef, uint32_t clear1, uint32_t clear2,
                         const uint16_t *toon, const uint8_t *texMem, const uint8_t *palMem);
void dos_mister_3d_polygon(const DosMister3dPolygon *polygon);
void dos_mister_3d_end(void);
// darken: the polygons' colours times (1 - darken), the DS's brightness-down effect on the 3D layer.
void dos_mister_3d_draw(int slot, float x, float y, float w, float h, int windowH, float darken);
// Flushes the cartridge save once it has been quiet for a while (runtime io.cpp); called once a frame.
void dos_io_save_tick(void);
void dos_mister_3d_stats(unsigned long long *frames, unsigned long long *batches, unsigned long long *uploads);

// ---- Engine A's lines split around the 3D layer (written by the runtime's gpu2d.cpp) -----------------------------
// under: what lies behind the 3D layer (opaque); over: what lies in front of it (alpha 0 where nothing does).
// Both ARGB8888 before master brightness, which stays per line in bright[] (the raw MASTER_BRIGHT value) and is
// applied on the GPU. valid[y]: the line was split; other lines are in the 2D framebuffer as usual.
typedef struct DosMisterSplit {
    uint32_t under[256 * 192];
    uint32_t over[256 * 192];
    uint16_t bright[192];
    uint8_t valid[192];
    uint8_t screen; // which screen (0 top, 1 bottom) engine A drew
    uint16_t fade3d; // BLDCNT brightness on the 3D layer as first target: mode (2 up, 3 down) << 8 | EVY
} DosMisterSplit;

DosMisterSplit *dos_mister_split(int buffer);

// The 2D framebuffer index currently shown (gpu2d.cpp's front buffer).
unsigned dos_gpu2d_front_index(void);

// ---- Sound to /dev/MrAudio, controls ---------------------------------------------------------------------------
// Whether sound goes to Pinedra's audio device (DOS_MISTER_AUDIO, default on with the presenter).
bool dos_mister_audio_active(void);
// Interleaved stereo 16-bit frames at the DS output rate (32768 Hz), resampled to 48 kHz and written.
void dos_mister_audio_write(const int16_t *frames, uint32_t count);
// Since the start: how often the output ran dry, and output frames dropped as the device was full
void dos_mister_audio_stats(unsigned long long *gaps, unsigned long long *dropped);

#ifdef __cplusplus
}
#endif

#endif
