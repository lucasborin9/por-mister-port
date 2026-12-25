// dos-mister: the DS's 3D rendering engine on a fixed-function OpenGL 1.x GPU.
//
// On the MiSTer the GPU is Pinedra (libGL.so.1 from its SDK, opened at run time, no SDL): the FPGA rasterises and
// the driver works on the ARM's second core. On a PC the same code draws through the PC's OpenGL (an SDL3 window),
// to check what it draws against the software renderer and melonDS.
//
// It sits behind NitroSDK-PC's Gpu3dRenderer interface (gpu3d_internal.h) and takes the polygon list its geometry
// engine gathered: vertices already on the screen in pixels, with the 24-bit depth (or w) and w. Each polygon becomes
// a fan of triangles; runs of polygons with the same texture and state go to the GPU as one draw.
//
// What it does as the DS does:
// - opaque polygons in the order given, then translucent ones by their topmost line (or as given, manual sort)
// - textures of all seven formats, decoded from VRAM to RGBA once and cached while their bytes stay the same
// - modulate and decal modes, toon colours (without highlight's addition), polygon alpha, color 0 transparency,
//   transparent texels never drawn, the alpha test, the depth test (less, or equal), depth
//   writes of translucent polygons only when they ask, the clear colour and depth, the translucent polygon ID rule
// - fog, by each vertex's depth (FogOn below), for the black fog of a few of Dawn of Sorrow's rooms (the Lost Village
//   rooms 5, 6, 13 and 18, the Abyss rooms 17 and 18, found in R4)
// What it leaves out for now: shadow volumes (not drawn), edge marking, the DS's anti-aliasing (the GPU's own two
// samples a pixel stand in), wireframe polygons (drawn filled), the rear plane bitmap. Dawn of Sorrow uses none of
// these in the scenes measured.
//
// Environment:
//   NITROSDK_PC_RENDERER=gl    selects it (gpu3d.c)
//   DOS_GL_BACKEND=pinedra|sdl default: pinedra when libGL.so.1 is Pinedra's, else sdl
//   DOS_GL_SCALE=N             draws at N times the DS's size (default 1)
//   DOS_GL_READBACK=0|1        reads each frame back for line() (default 1); 0 for timing
//   DOS_GL_SHOW=1              (sdl) shows the window
//
// Composite mode (dos_gl3d_set_composite, for the 2D renderer port/gl2d): each render clears only the depth of the
// 3D screen's rectangle (and its colour only when the clear colour is not transparent), into whatever the 2D layers
// behind it drew, and Finish neither swaps nor reads back: the caller does.

#include "gpu3d.h"
#include "gpu3d_internal.h"
#include "vram.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WIDTH 256
#define HEIGHT 192
#define WINDOW_W 640
#define WINDOW_H 480

#define REG16(a) (*(volatile const uint16_t *)(uintptr_t)(a))
#define REG8(a) (*(volatile const uint8_t *)(uintptr_t)(a))
#define REG32(a) (*(volatile const uint32_t *)(uintptr_t)(a))
// The 3D engine's registers as they are when a list is drawn, or were when dos_gl3d_hold took them
static struct {
    uint16_t cnt, clearDepth, toon[32], fogOffset;
    uint8_t alphaRef, fogTable[32];
    uint32_t clearColor, fogColor;
} sRegs;
#define REG_DISP3DCNT sRegs.cnt
#define REG_ALPHA_TEST_REF sRegs.alphaRef
#define REG_CLEAR_COLOR sRegs.clearColor
#define REG_CLEAR_DEPTH sRegs.clearDepth
#define REG_TOON_TABLE sRegs.toon
#define REG_FOG_COLOR sRegs.fogColor
#define REG_FOG_OFFSET sRegs.fogOffset
#define REG_FOG_TABLE sRegs.fogTable

#define DISP3DCNT_TEXTURES 0x0001
#define DISP3DCNT_ALPHA_TEST 0x0004
#define DISP3DCNT_ALPHA_BLEND 0x0008
#define DISP3DCNT_FOG_ALPHA_ONLY 0x0040
#define DISP3DCNT_FOG 0x0080
#define DISP3DCNT_FOG_SHIFT(cnt) (((cnt) >> 8) & 15)

#define ATTR_MODE(attr) (((attr) >> 4) & 3)
#define ATTR_DEPTH_WRITE_TRANSLUCENT 0x0800
#define ATTR_DEPTH_EQUAL 0x4000
#define ATTR_FOG 0x8000
#define ATTR_ALPHA(attr) (((attr) >> 16) & 31)

#define TEXTURE_SLOT_SIZE 0x20000
#define PALETTE_SLOT_SIZE 0x4000

// ---- OpenGL 1.x, declared here (no GL headers needed), loaded at run time -------------------------------------
enum {
    K_TRIANGLES = 0x0004,
    K_DEPTH_BUFFER_BIT = 0x0100,
    K_LESS = 0x0201,
    K_EQUAL = 0x0202,
    K_GREATER = 0x0204,
    K_SRC_ALPHA = 0x0302,
    K_ONE_MINUS_SRC_ALPHA = 0x0303,
    K_CULL_FACE = 0x0B44,
    K_DEPTH_TEST = 0x0B71,
    K_STENCIL_TEST = 0x0B90,
    K_NOTEQUAL = 0x0205,
    K_KEEP = 0x1E00,
    K_REPLACE = 0x1E01,
    K_STENCIL_BUFFER_BIT = 0x0400,
    K_ALPHA_TEST = 0x0BC0,
    K_DITHER = 0x0BD0,
    K_BLEND = 0x0BE2,
    K_SCISSOR_TEST = 0x0C11,
    K_UNPACK_ALIGNMENT = 0x0CF5,
    K_PACK_ALIGNMENT = 0x0D05,
    K_TEXTURE_2D = 0x0DE1,
    K_UNSIGNED_BYTE = 0x1401,
    K_UNSIGNED_SHORT = 0x1403,
    K_FLOAT = 0x1406,
    K_MODELVIEW = 0x1700,
    K_PROJECTION = 0x1701,
    K_RGBA = 0x1908,
    K_VENDOR = 0x1F00,
    K_RENDERER = 0x1F01,
    K_VERSION = 0x1F02,
    K_EXTENSIONS = 0x1F03,
    K_MODULATE = 0x2100,
    K_DECAL = 0x2101,
    K_TEXTURE_ENV_MODE = 0x2200,
    K_TEXTURE_ENV = 0x2300,
    K_NEAREST = 0x2600,
    K_TEXTURE_MAG_FILTER = 0x2800,
    K_TEXTURE_MIN_FILTER = 0x2801,
    K_TEXTURE_WRAP_S = 0x2802,
    K_TEXTURE_WRAP_T = 0x2803,
    K_REPEAT = 0x2901,
    K_COLOR_BUFFER_BIT = 0x4000,
    K_VERTEX_ARRAY = 0x8074,
    K_COLOR_ARRAY = 0x8076,
    K_TEXTURE_COORD_ARRAY = 0x8078,
    K_CLAMP_TO_EDGE = 0x812F,
    K_MIRRORED_REPEAT = 0x8370,
    K_UPPER_LEFT = 0x8CA2,
    K_WINDOW_VERTICES_PND = 0x1D105,
};

#define GL_FUNCS(X)                                                                                                   \
    X(void, Clear, (unsigned))                                                                                        \
    X(void, ClearColor, (float, float, float, float))                                                                 \
    X(void, ClearDepth, (double))                                                                                     \
    X(void, Viewport, (int, int, int, int))                                                                           \
    X(void, MatrixMode, (unsigned))                                                                                   \
    X(void, LoadIdentity, (void))                                                                                     \
    X(void, LoadMatrixf, (const float *))                                                                             \
    X(void, Enable, (unsigned))                                                                                       \
    X(void, Disable, (unsigned))                                                                                      \
    X(void, DepthFunc, (unsigned))                                                                                    \
    X(void, StencilFunc, (unsigned, int, unsigned))                                                                   \
    X(void, StencilOp, (unsigned, unsigned, unsigned))                                                                \
    X(void, ClearStencil, (int))                                                                                      \
    X(void, DepthMask, (unsigned char))                                                                               \
    X(void, BlendFunc, (unsigned, unsigned))                                                                          \
    X(void, AlphaFunc, (unsigned, float))                                                                             \
    X(void, GenTextures, (int, unsigned *))                                                                           \
    X(void, DeleteTextures, (int, const unsigned *))                                                                  \
    X(void, BindTexture, (unsigned, unsigned))                                                                        \
    X(void, TexParameteri, (unsigned, unsigned, int))                                                                 \
    X(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))                        \
    X(void, TexEnvi, (unsigned, unsigned, int))                                                                       \
    X(void, EnableClientState, (unsigned))                                                                            \
    X(void, VertexPointer, (int, unsigned, int, const void *))                                                        \
    X(void, ColorPointer, (int, unsigned, int, const void *))                                                         \
    X(void, TexCoordPointer, (int, unsigned, int, const void *))                                                      \
    X(void, DrawElements, (unsigned, int, unsigned, const void *))                                                    \
    X(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void *))                                             \
    X(void, PixelStorei, (unsigned, int))                                                                             \
    X(const unsigned char *, GetString, (unsigned))                                                                   \
    X(void, Finish, (void))                                                                                           \
    X(void, Scissor, (int, int, int, int))

#define GL_DECLARE(ret, name, args) static ret(*gl_##name) args;
GL_FUNCS(GL_DECLARE)
static void (*gl_WindowOriginPND)(unsigned);

// ---- Backends: Pinedra's driver calls, or an SDL3 window on a PC -----------------------------------------------
static int sBackend; // 1 pinedra, 2 sdl
static void (*pnd_swap)(void);
static SDL_Window *sWindow;
static bool sWindowVertices;
static int sScale = 1;
static bool sReadback = true;

static void *sLib;
static bool sComposite;
// In composite mode: where the DS's screen goes in the window, its scale, and the scissor box
static float sViewX, sViewY, sViewKx = 1.0f, sViewKy = 1.0f;
static int sViewBox[4];
static void *(*sAdopted)(const char *); // the GL calls of a context another file opened (dos_gl_adopt)

static void *GetPinedra(void *lib, const char *name) {
    static void *(*proc)(const char *);
    if (proc == NULL) {
        *(void **)&proc = dlsym(lib, "pnd_gl_get_proc");
    }
    void *p = dlsym(lib, name);
    return p != NULL ? p : proc != NULL ? proc(name) : NULL;
}

static bool OpenPinedra(void) {
    void *lib = dlopen("libGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (lib == NULL) {
        fprintf(stderr, "[gl3d] no libGL.so.1: %s\n", dlerror());
        return false;
    }
    int (*open)(int, int);
    void (*interval)(int);
    *(void **)&open = dlsym(lib, "pnd_gl_open");
    *(void **)&interval = dlsym(lib, "pnd_gl_swap_interval");
    *(void **)&pnd_swap = dlsym(lib, "pnd_gl_swap");
    sLib = lib;
    if (open == NULL || pnd_swap == NULL) {
        fprintf(stderr, "[gl3d] libGL.so.1 is not Pinedra's\n");
        return false;
    }
    if (!open(WINDOW_W, WINDOW_H)) {
        fprintf(stderr, "[gl3d] pnd_gl_open failed: is the Pinedra core loaded?\n");
        return false;
    }
    if (interval != NULL) {
        interval(0);
    }
#define GL_LOAD_PND(ret, name, args)                                                                                  \
    if ((*(void **)&gl_##name = GetPinedra(lib, "gl" #name)) == NULL) {                                               \
        fprintf(stderr, "[gl3d] no gl" #name "\n");                                                                   \
        return false;                                                                                                 \
    }
    GL_FUNCS(GL_LOAD_PND)
    *(void **)&gl_WindowOriginPND = GetPinedra(lib, "glWindowOriginPND");
    return true;
}

static bool OpenSdl(void) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        fprintf(stderr, "[gl3d] SDL video: %s\n", SDL_GetError());
        return false;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    const char *show = getenv("DOS_GL_SHOW");
    sWindow = SDL_CreateWindow("gl3d", WINDOW_W, WINDOW_H,
                               SDL_WINDOW_OPENGL | (show && *show == '1' ? 0 : SDL_WINDOW_HIDDEN));
    if (sWindow == NULL || SDL_GL_CreateContext(sWindow) == NULL) {
        fprintf(stderr, "[gl3d] SDL GL context: %s\n", SDL_GetError());
        return false;
    }
    SDL_GL_SetSwapInterval(0);
#define GL_LOAD_SDL(ret, name, args)                                                                                  \
    if ((*(void **)&gl_##name = (void *)SDL_GL_GetProcAddress("gl" #name)) == NULL) {                                 \
        fprintf(stderr, "[gl3d] no gl" #name "\n");                                                                   \
        return false;                                                                                                 \
    }
    GL_FUNCS(GL_LOAD_SDL)
    gl_WindowOriginPND = NULL;
    return true;
}

static void Swap(void) {
    if (sBackend == 1) {
        pnd_swap();
    } else {
        SDL_GL_SwapWindow(sWindow);
    }
}

// ---- Texture and palette slots, read in place (the render is synchronous) ----------------------------------------
static const uint8_t *sTex[4];
static int sTexBank[4]; // the bank in each slot
// While the host tells of every texture bank that the game takes away (dos_gl3d_track_banks): a number for each bank's
// contents, which stay the same until it is taken, and that of each slot in the frame held. 0: not known
static bool sTracked;
static uint32_t sBankStamp[4], sTexStamp[4], sLastStamp;
static const uint8_t *sPal[6];

static void FindSlots(void) {
    memset(sTex, 0, sizeof sTex);
    memset(sPal, 0, sizeof sPal);
    for (PcVramBank bank = PC_VRAM_A; bank <= PC_VRAM_D; bank++) {
        uint8_t cnt = pc_vram_bank_cnt(bank);
        if ((cnt & 0x87) == 0x83) {
            sTex[(cnt >> 3) & 3] = pc_vram_bank(bank);
            sTexBank[(cnt >> 3) & 3] = bank;
        }
    }
    if ((pc_vram_bank_cnt(PC_VRAM_E) & 0x87) == 0x83) {
        for (int i = 0; i < 4; i++) {
            sPal[i] = pc_vram_bank(PC_VRAM_E) + i * PALETTE_SLOT_SIZE;
        }
    }
    for (PcVramBank bank = PC_VRAM_F; bank <= PC_VRAM_G; bank++) {
        uint8_t cnt = pc_vram_bank_cnt(bank);
        if ((cnt & 0x87) == 0x83) {
            int ofs = (cnt >> 3) & 3;
            sPal[(ofs & 1) + (ofs >> 1) * 4] = pc_vram_bank(bank);
        }
    }
}

static void ReadRegs(void) {
    sRegs.cnt = REG16(0x04000060);
    sRegs.alphaRef = REG8(0x04000340);
    sRegs.clearColor = REG32(0x04000350);
    sRegs.clearDepth = REG16(0x04000354);
    for (int i = 0; i < 32; i++) {
        sRegs.toon[i] = REG16(0x04000380 + i * 2);
        sRegs.fogTable[i] = REG8(0x04000360 + i);
    }
    sRegs.fogColor = REG32(0x04000358);
    sRegs.fogOffset = REG16(0x0400035c);
}

// Everything but the textures that a list drawn later, on another thread, depends on: the registers, the slots, and
// the palettes, which the game rewrites every frame. The textures stay in place (pc_vram_texture_guard), but for the
// banks that the game took away to write to in the last frames, as some rooms do every frame: those are copied too
static bool sHeld;
static int sMoves[4];      // the frames for which a bank is still copied
static bool sCopied[4];    // whether the frame held has a copy of the bank
static uint8_t sBankCopy[4][0x20000];
// The parts of texture and palette memory that a frame's polygons use: only those are copied
#define USED_TEXTURE 1024
#define USED_PALETTE 256
static uint8_t sUsedTexture[4][TEXTURE_SLOT_SIZE / USED_TEXTURE], sUsedPalette[6][PALETTE_SLOT_SIZE / USED_PALETTE];
// The bank is taken away now. Whether the frame held can go on being drawn meanwhile
bool dos_gl3d_bank_moves(int bank) {
    sMoves[bank] = 60;
    sBankStamp[bank] = ++sLastStamp;
    return sCopied[bank];
}
void dos_gl3d_track_banks(void) {
    for (int bank = 0; bank < 4; bank++) {
        sBankStamp[bank] = ++sLastStamp;
    }
    sTracked = true;
}
static void MarkUsed(const Gpu3dPolygonList *list);
static void CopyUsed(uint8_t *to, const uint8_t *from, const uint8_t *used, int count, uint32_t size) {
    for (int i = 0; i < count; i++) {
        const int first = i;
        while (i < count && used[i]) {
            i++;
        }
        if (i > first) {
            memcpy(to + (uint32_t)first * size, from + (uint32_t)first * size, (uint32_t)(i - first) * size);
        }
    }
}
void dos_gl3d_hold(const Gpu3dPolygonList *list) {
    static uint8_t palettes[6][PALETTE_SLOT_SIZE];
    ReadRegs();
    FindSlots();
    MarkUsed(list);
    for (int slot = 0; slot < 4; slot++) {
        sTexStamp[slot] = sTracked && sTex[slot] != NULL ? sBankStamp[sTexBank[slot]] : 0;
    }
    for (int i = 0; i < 6; i++) {
        if (sPal[i] != NULL) {
            CopyUsed(palettes[i], sPal[i], sUsedPalette[i], PALETTE_SLOT_SIZE / USED_PALETTE, USED_PALETTE);
            sPal[i] = palettes[i];
        }
    }
    for (int bank = 0; bank < 4; bank++) {
        sCopied[bank] = false;
        for (int slot = 0; slot < 4 && sMoves[bank] > 0; slot++) {
            if (sTex[slot] == pc_vram_bank((PcVramBank)bank)) {
                CopyUsed(sBankCopy[bank], sTex[slot], sUsedTexture[slot], TEXTURE_SLOT_SIZE / USED_TEXTURE, USED_TEXTURE);
                sTex[slot] = sBankCopy[bank];
                sCopied[bank] = true;
            }
        }
        sMoves[bank] -= sMoves[bank] > 0;
    }
    sHeld = true;
}

static inline uint8_t TexByte(uint32_t a) {
    const uint8_t *s = sTex[(a >> 17) & 3];
    return s != NULL ? s[a & 0x1ffff] : 0;
}
static inline uint16_t TexHalf(uint32_t a) { return (uint16_t)(TexByte(a) | TexByte(a + 1) << 8); }
static inline uint8_t PalByte(uint32_t a) {
    const uint8_t *s = sPal[(a >> 14) % 6];
    return s != NULL ? s[a & 0x3fff] : 0;
}
static inline uint16_t PalColor(uint32_t a) { return (uint16_t)(PalByte(a) | PalByte(a + 1) << 8); }

// ---- Textures: decoded to RGBA, cached by their parameters while their bytes hash the same -----------------------
typedef struct TexInfo {
    int format, width, height;
    uint32_t base, palette;
    bool color0Transparent;
} TexInfo;

static TexInfo InfoOf(uint32_t param, uint32_t paletteBase) {
    int format = (param >> 26) & 7;
    return (TexInfo){
        .format = format,
        .width = 8 << ((param >> 20) & 7),
        .height = 8 << ((param >> 23) & 7),
        .base = (param & 0xffff) * 8,
        .palette = paletteBase * (format == 2 ? 8 : 16),
        .color0Transparent = (param & 0x20000000) != 0,
    };
}

static inline uint32_t Rgba(uint16_t c, int a5) {
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    uint32_t a = (uint32_t)(a5 * 255 + 15) / 31;
    return ((r << 3) | (r >> 2)) | ((g << 3) | (g >> 2)) << 8 | ((b << 3) | (b >> 2)) << 16 | a << 24;
}

static uint16_t Mix555(uint16_t a, uint16_t b, int wa, int wb, int total) {
    uint16_t out = 0;
    for (int shift = 0; shift < 15; shift += 5) {
        out |= (uint16_t)(((((a >> shift) & 31) * wa + ((b >> shift) & 31) * wb) / total) << shift);
    }
    return out;
}

static const int kBits[8] = {0, 8, 2, 4, 8, 2, 8, 16}; // a texel's, by format

static void DecodeAny(const TexInfo *t, uint32_t *out) {
    const int w = t->width, h = t->height;
    const uint32_t base = t->base, pal = t->palette;
    uint32_t lut[256];
    int count = t->format == 2 ? 4 : t->format == 3 ? 16 : t->format == 4 ? 256 : 0;
    for (int i = 0; i < count; i++) {
        lut[i] = Rgba(PalColor(pal + i * 2), (i == 0 && t->color0Transparent) ? 0 : 31);
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t texel = (uint32_t)(y * w + x);
            uint32_t c;
            switch (t->format) {
            case 1: {
                uint8_t v = TexByte(base + texel);
                int a3 = v >> 5;
                c = Rgba(PalColor(pal + (v & 31) * 2), a3 * 4 + a3 / 2);
                break;
            }
            case 2:
                c = lut[(TexByte(base + texel / 4) >> ((texel % 4) * 2)) & 3];
                break;
            case 3:
                c = lut[(TexByte(base + texel / 2) >> ((texel % 2) * 4)) & 15];
                break;
            case 4:
                c = lut[TexByte(base + texel)];
                break;
            case 5: {
                uint32_t blockAddress = base + (uint32_t)((y / 4) * (w / 4) + x / 4) * 4;
                int code = (TexByte(blockAddress + (y & 3)) >> ((x & 3) * 2)) & 3;
                uint32_t infoAddress =
                    0x20000 + (blockAddress & 0x1ffff) / 2 + ((blockAddress >> 17) == 2 ? 0x10000 : 0);
                uint16_t info = TexHalf(infoAddress);
                uint32_t pa = pal + (info & 0x3fff) * 4;
                int mode = info >> 14;
                uint16_t c0 = PalColor(pa), c1 = PalColor(pa + 2);
                int a = 31;
                uint16_t col;
                if (code == 0) {
                    col = c0;
                } else if (code == 1) {
                    col = c1;
                } else if (code == 2) {
                    col = (mode == 0 || mode == 2) ? PalColor(pa + 4)
                          : mode == 1              ? Mix555(c0, c1, 1, 1, 2)
                                                   : Mix555(c0, c1, 5, 3, 8);
                } else {
                    col = mode == 2 ? PalColor(pa + 6) : mode == 3 ? Mix555(c0, c1, 3, 5, 8) : 0;
                    a = (mode == 2 || mode == 3) ? 31 : 0;
                }
                c = Rgba(col, a);
                break;
            }
            case 6: {
                uint8_t v = TexByte(base + texel);
                c = Rgba(PalColor(pal + (v & 7) * 2), v >> 3);
                break;
            }
            case 7: {
                uint16_t v = TexHalf(base + texel * 2);
                c = Rgba(v & 0x7fff, (v & 0x8000) ? 31 : 0);
                break;
            }
            default:
                c = 0xffffffffu;
                break;
            }
            out[texel] = c;
        }
    }
}

// The usual texture: its texels in one slot, a palette or 16-bit colours. A new screen brings up to 70 at once, and
// DecodeAny, which works out the format and the slot for each texel, took some 30 ns for each: a late frame at a door
static void Decode(const TexInfo *t, uint32_t *out) {
    const uint32_t count = (uint32_t)(t->width * t->height), size = count * (uint32_t)kBits[t->format] / 8;
    const uint8_t *in = sTex[(t->base >> 17) & 3];
    if (in == NULL || t->format == 0 || t->format == 5 || (t->base & 0x1ffff) + size > TEXTURE_SLOT_SIZE) {
        DecodeAny(t, out);
        return;
    }
    in += t->base & 0x1ffff;
    uint32_t lut[256];
    const bool first = t->color0Transparent;
    switch (t->format) {
    case 1: // 5 bits of colour, 3 of alpha
        for (uint32_t i = 0; i < 256; i++) {
            const int a3 = (int)(i >> 5);
            lut[i] = Rgba(PalColor(t->palette + (i & 31) * 2), a3 * 4 + a3 / 2);
        }
        break;
    case 6: // 3 bits of colour, 5 of alpha
        for (uint32_t i = 0; i < 256; i++) {
            lut[i] = Rgba(PalColor(t->palette + (i & 7) * 2), (int)(i >> 3));
        }
        break;
    case 7:
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t v = (uint32_t)in[2 * i] | (uint32_t)in[2 * i + 1] << 8;
            out[i] = ((v & 0x1f) << 3 | (v & 0x1f) >> 2) | ((v & 0x3e0) << 6 | (v & 0x380) << 1) |
                     ((v & 0x7c00) << 9 | (v & 0x7000) << 4) | ((v & 0x8000) ? 0xff000000u : 0);
        }
        return;
    default: {
        const uint32_t colors = 1u << kBits[t->format];
        for (uint32_t i = 0; i < colors; i++) {
            lut[i] = Rgba(PalColor(t->palette + i * 2), i == 0 && first ? 0 : 31);
        }
        break;
    }
    }
    if (t->format == 2) {
        for (uint32_t i = 0; i < size; i++, out += 4) {
            const uint32_t v = in[i];
            out[0] = lut[v & 3], out[1] = lut[(v >> 2) & 3], out[2] = lut[(v >> 4) & 3], out[3] = lut[v >> 6];
        }
    } else if (t->format == 3) {
        for (uint32_t i = 0; i < size; i++, out += 2) {
            const uint32_t v = in[i];
            out[0] = lut[v & 15], out[1] = lut[v >> 4];
        }
    } else {
        for (uint32_t i = 0; i < count; i++) {
            out[i] = lut[in[i]];
        }
    }
}

// FNV-1a over a range of texture or palette memory, a slot's run at a time
static uint32_t HashRange(bool palette, uint32_t address, uint32_t length, uint32_t h) {
    while (length > 0) {
        uint32_t slotSize = palette ? PALETTE_SLOT_SIZE : TEXTURE_SLOT_SIZE;
        uint32_t offset = address & (slotSize - 1);
        uint32_t run = SDL_min(length, slotSize - offset);
        const uint8_t *slot = palette ? sPal[(address >> 14) % 6] : sTex[(address >> 17) & 3];
        if (slot == NULL) {
            h = (h ^ 0xa5) * 16777619u;
        } else {
            const uint8_t *p = slot + offset;
            uint32_t i = 0;
            if (run >= 64) {
                // Eight sums side by side, which the Cortex-A9 works out in its vector unit
                typedef uint32_t Four __attribute__((vector_size(16)));
                Four a = {h, 1, 2, 3}, b = {4, 5, 6, 7};
                for (; i + 32 <= run; i += 32) {
                    Four v, w;
                    memcpy(&v, p + i, 16);
                    memcpy(&w, p + i + 16, 16);
                    a = (a ^ v) * 16777619u;
                    b = (b ^ w) * 16777619u;
                }
                for (int k = 0; k < 4; k++) {
                    h = (h ^ a[k]) * 16777619u;
                    h = (h ^ b[k]) * 16777619u;
                }
            }
            for (; i + 4 <= run; i += 4) {
                uint32_t v;
                memcpy(&v, p + i, 4);
                h = (h ^ v) * 16777619u;
            }
            for (; i < run; i++) {
                h = (h ^ p[i]) * 16777619u;
            }
        }
        address += run;
        length -= run;
    }
    return h;
}

static void MarkUsed(const Gpu3dPolygonList *list) {
    static const uint32_t kPalette[8] = {0, 64, 8, 32, 512, 0, 16, 0}; // bytes, as HashTexture reads them
    uint32_t param = 0, palette = 0;
    memset(sUsedTexture, 0, sizeof sUsedTexture);
    memset(sUsedPalette, 0, sizeof sUsedPalette);
    for (int i = 0; i < list->count; i++) {
        const Gpu3dPolygon *p = &list->polygons[i];
        if (p->texImage == param && p->paletteBase == palette) {
            continue;
        }
        param = p->texImage;
        palette = p->paletteBase;
        const TexInfo t = InfoOf(param, palette);
        if (t.format == 5) { // its blocks' indices lie elsewhere, and reach any palette
            memset(sUsedTexture, 1, sizeof sUsedTexture);
            memset(sUsedPalette, 1, sizeof sUsedPalette);
            return;
        }
        const uint32_t size = (uint32_t)(t.width * t.height * kBits[t.format]) / 8;
        for (uint32_t a = t.base / USED_TEXTURE; size > 0 && a <= (t.base + size - 1) / USED_TEXTURE; a++) {
            sUsedTexture[(a / (TEXTURE_SLOT_SIZE / USED_TEXTURE)) & 3][a % (TEXTURE_SLOT_SIZE / USED_TEXTURE)] = 1;
        }
        const uint32_t colors = kPalette[t.format];
        for (uint32_t a = t.palette / USED_PALETTE; colors > 0 && a <= (t.palette + colors - 1) / USED_PALETTE; a++) {
            sUsedPalette[(a / (PALETTE_SLOT_SIZE / USED_PALETTE)) % 6][a % (PALETTE_SLOT_SIZE / USED_PALETTE)] = 1;
        }
    }
}

// The texels' sum, then the whole texture's from that and the palette
static uint32_t HashTexels(const TexInfo *t) {
    return HashRange(false, t->base, (uint32_t)(t->width * t->height) * kBits[t->format] / 8, 2166136261u);
}

static uint32_t HashTexture(const TexInfo *t, uint32_t h) {
    uint32_t texels = (uint32_t)(t->width * t->height);
    switch (t->format) {
    case 1: h = HashRange(true, t->palette, 64, h); break;
    case 2: h = HashRange(true, t->palette, 8, h); break;
    case 3: h = HashRange(true, t->palette, 32, h); break;
    case 4: h = HashRange(true, t->palette, 512, h); break;
    case 6: h = HashRange(true, t->palette, 16, h); break;
    case 5: {
        // The blocks' palette indices, and the palette as far as the largest of them reaches
        uint32_t infoAddress = 0x20000 + (t->base & 0x1ffff) / 2 + ((t->base >> 17) == 2 ? 0x10000 : 0);
        uint32_t blocks = texels / 16, top = 0;
        h = HashRange(false, infoAddress, blocks * 2, h);
        for (uint32_t i = 0; i < blocks; i++) {
            top = SDL_max(top, (uint32_t)(TexHalf(infoAddress + i * 2) & 0x3fff));
        }
        h = HashRange(true, t->palette, top * 4 + 8, h);
        break;
    }
    default: break;
    }
    return h;
}

#define CACHE_SIZE 4096 // a power of two
// A texture's earlier contents stay uploaded too, the last used first: some rooms switch a palette back and forth
// every frame (the snowy forest's backdrop, the first boss's room), and each switch cost a decode and an upload
#define VERSIONS 3
typedef struct CacheEntry {
    uint64_t key; // 0: empty
    uint32_t hash, texels; // HashTexture's sum, HashTexels's
    uint32_t stamp[2];     // sTexStamp of the texels' first and last slot when they were summed
    uint32_t checkedFrame;
    unsigned name;
    int versions;                   // earlier contents kept, the last used first
    uint32_t versionHash[VERSIONS]; // their HashTexture sums
    unsigned versionName[VERSIONS];
} CacheEntry;
static CacheEntry sCache[CACHE_SIZE];
static int sCacheUsed;
static uint32_t sFrame;
static uint32_t sDecoded[1024 * 1024];

// Stats for the replay (dos-mister): frames, batches, polygons, uploads, seconds issuing
unsigned long long g_dos_gl_stats[4];
double g_dos_gl_issue_seconds;
unsigned long long g_dos_gl_stencil_frames;
// For DOS_FRAME_LOG: the texels uploaded, and the times the cache was full and emptied
unsigned long long g_dos_gl_uploaded_texels, g_dos_gl_cache_flushes;
int g_dos_gl_ready; // set once a context is open

static void FlushCache(void) {
    for (int i = 0; i < CACHE_SIZE; i++) {
        if (sCache[i].key != 0) {
            gl_DeleteTextures(1, &sCache[i].name);
            if (sCache[i].versions > 0) {
                gl_DeleteTextures(sCache[i].versions, sCache[i].versionName);
            }
        }
    }
    memset(sCache, 0, sizeof sCache);
    sCacheUsed = 0;
}

static void FlushBatch(void);

static int Wrap(bool repeat, bool flip) { return !repeat ? K_CLAMP_TO_EDGE : flip ? K_MIRRORED_REPEAT : K_REPEAT; }

static unsigned TextureFor(uint32_t param, uint32_t paletteBase) {
    uint64_t key = ((uint64_t)(param & 0x3fffffff) << 16 | (paletteBase & 0x1fff)) + 1;
    uint32_t slot = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 52) & (CACHE_SIZE - 1);
    while (sCache[slot].key != 0 && sCache[slot].key != key) {
        slot = (slot + 1) & (CACHE_SIZE - 1);
    }
    CacheEntry *e = &sCache[slot];
    if (e->key == key && e->checkedFrame == sFrame) {
        return e->name;
    }
    TexInfo t = InfoOf(param, paletteBase);
    // Texels in banks that stayed in place since they were summed are still the same
    const uint32_t size = (uint32_t)(t.width * t.height * kBits[t.format]) / 8;
    const uint32_t from = t.base >> 17, to = size > 0 ? (t.base + size - 1) >> 17 : from;
    const uint32_t stamp[2] = {to - from < 2 ? sTexStamp[from & 3] : 0, to - from < 2 ? sTexStamp[to & 3] : 0};
    const bool same = e->key == key && stamp[0] != 0 && stamp[1] != 0 && e->stamp[0] == stamp[0] && e->stamp[1] == stamp[1];
    const uint32_t texels = same ? e->texels : HashTexels(&t);
    uint32_t hash = HashTexture(&t, texels);
    if (e->key == key && e->hash == hash) {
        memcpy(e->stamp, stamp, sizeof stamp);
        e->checkedFrame = sFrame;
        return e->name;
    }
    if (e->key == key) {
        // Contents it had before and still uploaded, or else the oldest kept goes and its texture takes the new ones
        int i = 0;
        while (i < e->versions && e->versionHash[i] != hash) {
            i++;
        }
        const bool kept = i < e->versions;
        unsigned name;
        if (kept) {
            name = e->versionName[i];
        } else if (e->versions < VERSIONS) {
            i = e->versions++;
            gl_GenTextures(1, &name);
        } else {
            i = VERSIONS - 1;
            name = e->versionName[i];
        }
        memmove(&e->versionHash[1], &e->versionHash[0], sizeof e->versionHash[0] * (size_t)i);
        memmove(&e->versionName[1], &e->versionName[0], sizeof e->versionName[0] * (size_t)i);
        e->versionHash[0] = e->hash;
        e->versionName[0] = e->name;
        e->name = name;
        if (kept) {
            e->hash = hash;
            e->texels = texels;
            memcpy(e->stamp, stamp, sizeof stamp);
            e->checkedFrame = sFrame;
            return name;
        }
    }
    if (e->key == 0) {
        if (sCacheUsed >= CACHE_SIZE * 3 / 4) {
            FlushCache();
            g_dos_gl_cache_flushes++;
            return TextureFor(param, paletteBase);
        }
        e->key = key;
        gl_GenTextures(1, &e->name);
        sCacheUsed++;
    }
    e->hash = hash;
    e->texels = texels;
    memcpy(e->stamp, stamp, sizeof stamp);
    e->checkedFrame = sFrame;
    Decode(&t, sDecoded);
    FlushBatch(); // the polygons waiting to be drawn take the texture bound now
    gl_BindTexture(K_TEXTURE_2D, e->name);
    // The filters before the image, so that the upload takes the driver's short way
    gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
    gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
    gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, Wrap(param & 0x10000, param & 0x40000));
    gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, Wrap(param & 0x20000, param & 0x80000));
    gl_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, t.width, t.height, 0, K_RGBA, K_UNSIGNED_BYTE, sDecoded);
    g_dos_gl_stats[3]++;
    g_dos_gl_uploaded_texels += (unsigned long long)(t.width * t.height);
    return e->name;
}

// ---- Drawing -------------------------------------------------------------------------------------------------
typedef struct GlVertex {
    float x, y, z, w;
    float s, t;
    uint8_t r, g, b, a;
} GlVertex;

#define MAX_VERTICES (GPU3D_MAX_POLYGONS * GPU3D_POLYGON_VERTICES)
#define MAX_INDICES (GPU3D_MAX_POLYGONS * (GPU3D_POLYGON_VERTICES - 2) * 3)
static GlVertex sVertices[MAX_VERTICES];
static uint16_t sIndices[MAX_INDICES];

typedef struct DrawState {
    unsigned texture; // 0: untextured
    int env;
    int stencil; // a translucent polygon's ID and 1, where one may lie over another of the same ID; 0 without
    bool blend, depthWrite, depthEqual;
} DrawState;

static DrawState sState;
static bool sStateValid;
static int sBatchStart, sIndexCount, sVertexCount;

static void ApplyState(const DrawState *s) {
    if (!sStateValid || s->texture != sState.texture) {
        if (s->texture == 0) {
            gl_Disable(K_TEXTURE_2D);
        } else {
            if (!sStateValid || sState.texture == 0) {
                gl_Enable(K_TEXTURE_2D);
            }
            gl_BindTexture(K_TEXTURE_2D, s->texture);
        }
    }
    if (!sStateValid || s->env != sState.env) {
        gl_TexEnvi(K_TEXTURE_ENV, K_TEXTURE_ENV_MODE, s->env);
    }
    if (!sStateValid || s->blend != sState.blend) {
        (s->blend ? gl_Enable : gl_Disable)(K_BLEND);
    }
    if (!sStateValid || s->stencil != sState.stencil) {
        if (s->stencil == 0) {
            gl_Disable(K_STENCIL_TEST);
        } else {
            if (!sStateValid || sState.stencil == 0) {
                gl_Enable(K_STENCIL_TEST);
                gl_StencilOp(K_KEEP, K_KEEP, K_REPLACE);
            }
            gl_StencilFunc(K_NOTEQUAL, s->stencil, 0xff);
        }
    }
    if (!sStateValid || s->depthWrite != sState.depthWrite) {
        gl_DepthMask(s->depthWrite);
    }
    if (!sStateValid || s->depthEqual != sState.depthEqual) {
        gl_DepthFunc(s->depthEqual ? K_EQUAL : K_LESS);
    }
    sState = *s;
    sStateValid = true;
}

static void FlushBatch(void) {
    int count = sIndexCount - sBatchStart;
    if (count > 0) {
        gl_DrawElements(K_TRIANGLES, count, K_UNSIGNED_SHORT, &sIndices[sBatchStart]);
        g_dos_gl_stats[1]++;
    }
    sBatchStart = sIndexCount;
}

static float TopY(const Gpu3dPolygon *p) {
    float y = p->vertices[0].y;
    for (int k = 1; k < p->vertexCount; k++) {
        y = SDL_min(y, p->vertices[k].y);
    }
    return y;
}

// The DS draws no translucent pixel over another of the same polygon ID. Only where such polygons overlap does that
// take a stencil test; most frames have none
static bool sSameIdOverlaps;

static bool SameIdOverlaps(const Gpu3dPolygonList *list, const int *order, int count) {
    enum { MOST = 512 };
    static float box[MOST][4];
    count = SDL_min(count, MOST);
    for (int i = 0; i < count; i++) {
        const Gpu3dPolygon *p = &list->polygons[order[i]];
        float *b = box[i];
        b[0] = b[2] = p->vertices[0].x;
        b[1] = b[3] = p->vertices[0].y;
        for (int k = 1; k < p->vertexCount; k++) {
            b[0] = SDL_min(b[0], p->vertices[k].x);
            b[1] = SDL_min(b[1], p->vertices[k].y);
            b[2] = SDL_max(b[2], p->vertices[k].x);
            b[3] = SDL_max(b[3], p->vertices[k].y);
        }
        for (int j = 0; j < i; j++) {
            // More than half a pixel, as neighbours share their edges
            if ((((list->polygons[order[j]].attr ^ p->attr) >> 24) & 63) == 0 && box[j][0] + 0.5f < b[2] &&
                b[0] + 0.5f < box[j][2] && box[j][1] + 0.5f < b[3] && b[1] + 0.5f < box[j][3]) {
                return true;
            }
        }
    }
    return false;
}

// The fog's density at a depth of the depth buffer's upper 15 bits, 0 to 128, as the software renderer has it: the
// table's 32 entries at FOG_OFFSET plus 1 to 32 steps of 0x400 >> the shift, in a straight line between two
static int FogDensity(int depth) {
    int step = SDL_max(1, 0x400 >> DISP3DCNT_FOG_SHIFT(REG_DISP3DCNT));
    int from = depth - (REG_FOG_OFFSET & 0x7fff) - step;
    int index = from < 0 ? 0 : from / step;
    int fraction = from < 0 ? 0 : from % step;
    int first = REG_FOG_TABLE[SDL_min(index, 31)] & 0x7f;
    int second = REG_FOG_TABLE[SDL_min(index + 1, 31)] & 0x7f;
    int density = index >= 31 ? first : first + (second - first) * fraction / step;
    return density == 127 ? 128 : density;
}

// Fog as the vertices can carry it, its density worked out at each vertex instead of each pixel. The DS mixes each
// fogged pixel toward the fog colour and its alpha toward the fog's alpha, by the density at its depth, after the
// polygons; the 2D engine then blends the 3D layer by that alpha over the layer below. With the fog colour black, the
// colour and alpha mixed are the polygon's own times (1 - density). Dawn of Sorrow's fog is black with alpha 0, and
// what lies under its fogged rooms is black: an opaque polygon there comes out as its colour times (1 - density)
// squared, drawn without blending, so it still hides what is behind it; a translucent one has its colour and alpha
// times (1 - density). Left out: a translucent polygon that keeps the depth below takes the fog of that depth on the DS
// (in the Abyss, the far wall's layer over it stays too bright here); fog of another colour (only its alpha is done)
static bool sFogLogged;

static bool FogOn(uint32_t attr) {
    return (REG_DISP3DCNT & DISP3DCNT_FOG) && (attr & ATTR_FOG);
}

static bool FogBlack(void) {
    return !(REG_DISP3DCNT & DISP3DCNT_FOG_ALPHA_ONLY) && REG_FOG_COLOR == 0;
}

// The Cortex-A9 has no instruction for floorf: a call each time, for some 2,000 numbers a frame
static inline int Floor(float x) {
    const int i = (int)x;
    return i - ((float)i > x);
}
static inline int Ceil(float x) {
    const int i = (int)x;
    return i + ((float)i < x);
}

// Along one axis, where the sides at the DS's columns or lines go, on the window's whole pixels: worked out once, as a
// frame can have 2,000 quads. The DS's 0 is at view in the window, k times as large
#define FIT_BEFORE 64
#define FIT_SIDES 384
typedef struct FitSides {
    float view, k, perK, at[FIT_SIDES];
} FitSides;

static float SideOf(const FitSides *f, int side) {
    return ((float)Ceil(f->view + (float)side * f->k - 0.5f) - f->view) * f->perK;
}

static void SetSides(FitSides *f, float view, float k) {
    f->view = view, f->k = k, f->perK = 1.0f / k;
    for (int i = 0; i < FIT_SIDES; i++) {
        f->at[i] = SideOf(f, i - FIT_BEFORE);
    }
}

static inline float SideAt(const FitSides *f, int side) {
    const unsigned i = (unsigned)(side + FIT_BEFORE);
    return i < FIT_SIDES ? f->at[i] : SideOf(f, side);
}

// A quad that shows its texture texel for pixel, as the games' tiles and most sprites are, put on whole pixels of the
// window, with every one of them taking the texel the DS shows there. Else thin lines come up between tiles, most of all
// at 2.5 times, where the window's pixels have their middle 0, 0.2, 0.4, 0.6 or 0.8 into a DS pixel:
// - the games draw mirrored tiles a quarter of a texel back, so the last pixels took the texel beside the tile;
// - the corners come out some 0.02 off the whole DS pixel, so the first pixels took the tile above, past its end;
// - Pinedra takes two samples a pixel and the texture at its middle: a side inside a pixel mixed the two tiles, one of
//   them read past its end.
// A scaled quad's sides go by the same rule, or a gap a pixel wide opens beside a piece of the same sprite that isn't
// scaled (OoE cuts them so); its texture stays where it was, but for the first and last pixels, which stay inside it.
// Along one axis, from p0 to p1 with the texture from s0 to s1.
// False: too small, left as it is
static bool FitAxis(const FitSides *f, float *p0, float *p1, float *s0, float *s1) {
    const float length = *p1 - *p0, texels = *s1 - *s0, size = fabsf(length);
    if (!(size >= 0.5f)) {
        return false;
    }
    // The DS's pixels are those whose middle lies inside, and then the window's likewise
    const float side0 = SideAt(f, Ceil(*p0 - 0.5f)), side1 = SideAt(f, Ceil(*p1 - 0.5f));
    if (!(fabsf(fabsf(texels) - size) <= 0.1f)) {
        const float half = length > 0 ? 0.5f * f->perK : -0.5f * f->perK, span = side1 - side0 - 2 * half;
        if (!(span * length > 0)) {
            return false; // a window pixel or none
        }
        // How far along the texture the middles of the first and the last pixel are, a tenth of a texel inside at least
        const float in = fabsf(texels) > 0.4f ? 0.1f / fabsf(texels) : 0.25f, per = 1.0f / length;
        float a = (side0 + half - *p0) * per, b = (side1 - half - *p0) * per;
        a = a < in ? in : a, b = b > 1 - in ? 1 - in : b;
        const float step = (b - a) / span * half, from = *s0;
        *s0 = from + (a - step) * texels, *s1 = from + (b + step) * texels;
        *p0 = side0, *p1 = side1;
        return true;
    }
    const float pixel = (float)Floor((*p0 + *p1) * 0.5f), way = (texels > 0) == (length > 0) ? 1.0f : -1.0f;
    // Where the texture is at that pixel's left or top side: the side of the texel in its middle, and a tenth inside,
    // which leaves the same room before the first of the window's pixels as after the last
    const float at = (float)Floor(*s0 + (pixel + 0.5f - *p0) * way) + (way > 0 ? 0.1f : 0.9f);
    *p0 = side0, *p1 = side1;
    *s0 = at + (*p0 - pixel) * way;
    *s1 = at + (*p1 - pixel) * way;
    return true;
}

// The numbers' bits, compared in the CPU's own registers: the A9 waits each time for the outcome of a float's comparison
static inline uint32_t Bits(const float *x) {
    uint32_t bits;
    memcpy(&bits, x, sizeof bits);
    return bits;
}

static inline bool Near(const float *a, const float *b) { // clipping leaves a little between equal ones
    return Bits(a) == Bits(b) || fabsf(*a - *b) < 0.05f;
}

// The polygon's vertices, or copies on the DS's pixels
static const Gpu3dVertex *FitQuad(const Gpu3dPolygon *p, bool textured, Gpu3dVertex fit[4]) {
    const Gpu3dVertex *v = p->vertices;
    const uint32_t one = 0x3f800000; // 1.0f
    if (p->vertexCount != 4 || ((Bits(&v[0].w) ^ one) | (Bits(&v[1].w) ^ one) | (Bits(&v[2].w) ^ one) |
                                (Bits(&v[3].w) ^ one)) != 0) {
        return v; // cut by the screen's side, or part of something in perspective
    }
    // The corners beside the first one along x and along y
    const int h = Near(&v[0].y, &v[1].y) ? 1 : 3, u = 4 - h;
    if (!Near(&v[h].y, &v[0].y) || !Near(&v[u].x, &v[0].x) || !Near(&v[2].x, &v[h].x) || !Near(&v[2].y, &v[u].y) ||
        (textured && (!Near(&v[h].t, &v[0].t) || !Near(&v[u].s, &v[0].s) || !Near(&v[2].s, &v[h].s) || !Near(&v[2].t, &v[u].t)))) {
        return v;
    }
    static FitSides across, down;
    if (Bits(&across.view) != Bits(&sViewX) || Bits(&across.k) != Bits(&sViewKx)) {
        SetSides(&across, sViewX, sViewKx);
    }
    if (Bits(&down.view) != Bits(&sViewY) || Bits(&down.k) != Bits(&sViewKy)) {
        SetSides(&down, sViewY, sViewKy);
    }
    memcpy(fit, v, 4 * sizeof *v);
    if (FitAxis(&across, &fit[0].x, &fit[h].x, &fit[0].s, &fit[h].s)) {
        fit[u].x = fit[0].x, fit[u].s = fit[0].s;
        fit[2].x = fit[h].x, fit[2].s = fit[h].s;
    }
    if (FitAxis(&down, &fit[0].y, &fit[u].y, &fit[0].t, &fit[u].t)) {
        fit[h].y = fit[0].y, fit[h].t = fit[0].t;
        fit[2].y = fit[u].y, fit[2].t = fit[u].t;
    }
    return fit;
}

static void AddPolygon(const Gpu3dPolygon *p, bool wBuffer) {
    uint32_t attr = p->attr;
    int mode = ATTR_MODE(attr);
    if (mode == 3 || p->vertexCount < 3 || sVertexCount + p->vertexCount > MAX_VERTICES) {
        return; // shadow volumes are left out
    }
    uint16_t cnt = REG_DISP3DCNT;
    int format = (p->texImage >> 26) & 7;
    bool textured = (cnt & DISP3DCNT_TEXTURES) && format != 0;
    DrawState s = {
        .texture = textured ? TextureFor(p->texImage, p->paletteBase) : 0,
        .env = mode == 1 ? K_DECAL : K_MODULATE,
        .stencil = p->translucent && sSameIdOverlaps ? (int)((attr >> 24) & 63) + 1 : 0,
        .blend = (p->translucent && (cnt & DISP3DCNT_ALPHA_BLEND)) || (FogOn(attr) && !FogBlack()),
        .depthWrite = !p->translucent || (attr & ATTR_DEPTH_WRITE_TRANSLUCENT),
        .depthEqual = (attr & ATTR_DEPTH_EQUAL) != 0,
    };
    if (!sStateValid || memcmp(&s, &sState, sizeof s) != 0) {
        FlushBatch();
        ApplyState(&s);
    }
    TexInfo t = InfoOf(p->texImage, p->paletteBase);
    float invW = 1.0f / (float)t.width, invH = 1.0f / (float)t.height;
    int alpha5 = ATTR_ALPHA(attr) == 0 ? 31 : ATTR_ALPHA(attr);
    uint8_t a8 = (uint8_t)(alpha5 * 8 + 7); // the DS blends by (alpha + 1) / 32
    bool fog = FogOn(attr);
    bool fogColor = fog && !(cnt & DISP3DCNT_FOG_ALPHA_ONLY);
    int fogAlpha = (int)((REG_FOG_COLOR >> 16) & 31);
    if (fogColor && (REG_FOG_COLOR & 0x7fff) != 0 && !sFogLogged) {
        fprintf(stderr, "dos-mister: fog of colour %04x: only its alpha is drawn\n", REG_FOG_COLOR & 0x7fff);
        sFogLogged = true;
    }
    int first = sVertexCount;
    Gpu3dVertex fit[4];
    const Gpu3dVertex *vertices = FitQuad(p, textured, fit);
    for (int k = 0; k < p->vertexCount; k++) {
        const Gpu3dVertex *v = &vertices[k];
        GlVertex *o = &sVertices[sVertexCount++];
        float w = v->w > 1e-6f ? v->w : 1e-6f;
        float depth = wBuffer ? w / (w + 1.0f) : v->z * (1.0f / 16777216.0f);
        // A polygon a little out of the view's depth still shows on the DS
        depth = SDL_clamp(depth, 0.0f, 1.0f);
        float x = sViewX + v->x * sViewKx, y = sViewY + v->y * sViewKy;
        if (sWindowVertices) {
            o->x = x;
            o->y = y;
            o->z = depth;
            o->w = 1.0f / w;
        } else {
            // Clip coordinates that the projection (Begin) maps back to these pixels, w kept for perspective
            o->x = x * w;
            o->y = y * w;
            o->z = depth * w;
            o->w = w;
        }
        o->s = v->s * invW;
        o->t = v->t * invH;
        float r = v->r, g = v->g, b = v->b;
        if (mode == 2) {
            uint16_t toon = REG_TOON_TABLE[(int)r & 31];
            r = (float)(toon & 31);
            g = (float)((toon >> 5) & 31);
            b = (float)((toon >> 10) & 31);
        }
        o->r = (uint8_t)SDL_clamp(r * (255.0f / 31.0f) + 0.5f, 0.0f, 255.0f);
        o->g = (uint8_t)SDL_clamp(g * (255.0f / 31.0f) + 0.5f, 0.0f, 255.0f);
        o->b = (uint8_t)SDL_clamp(b * (255.0f / 31.0f) + 0.5f, 0.0f, 255.0f);
        o->a = a8;
        if (fog) {
            // The depth buffer's upper 15 bits, which for w are 20.12 fixed point
            float buffer = wBuffer ? v->w * 4096.0f : v->z;
            int density = FogDensity((int)SDL_clamp(buffer, 0.0f, (float)0xffffff) >> 9);
            int keep = 128 - density;
            if (FogBlack() && !p->translucent) {
                keep = keep * keep / 128; // over black: its colour times its alpha, both times (1 - density)
            } else {
                o->a = (uint8_t)((fogAlpha * 255 / 31 * density + o->a * keep) / 128);
            }
            if (fogColor && (REG_FOG_COLOR & 0x7fff) == 0) {
                o->r = (uint8_t)(o->r * keep / 128);
                o->g = (uint8_t)(o->g * keep / 128);
                o->b = (uint8_t)(o->b * keep / 128);
            }
        }
    }
    for (int k = 1; k + 1 < p->vertexCount; k++) {
        sIndices[sIndexCount++] = (uint16_t)first;
        sIndices[sIndexCount++] = (uint16_t)(first + k);
        sIndices[sIndexCount++] = (uint16_t)(first + k + 1);
    }
    g_dos_gl_stats[2]++;
}

static void SetMatrices(void) {
    gl_Viewport(0, 0, WINDOW_W, WINDOW_H);
    if (!sWindowVertices) {
        // Pixels from the top left, depth 0 to 1, from clip coordinates (x w, y w, z w, w)
        const float m[16] = {
            2.0f / WINDOW_W, 0, 0, 0, 0, -2.0f / WINDOW_H, 0, 0, 0, 0, 2.0f, 0, -1.0f, 1.0f, -1.0f, 1.0f,
        };
        gl_MatrixMode(K_PROJECTION);
        gl_LoadMatrixf(m);
        gl_MatrixMode(K_MODELVIEW);
        gl_LoadIdentity();
    }
}

static void Begin(void) {
    SetMatrices();
    gl_Disable(K_CULL_FACE);
    gl_Disable(K_DITHER);
    gl_Disable(K_SCISSOR_TEST);
    gl_Enable(K_DEPTH_TEST);
    gl_BlendFunc(K_SRC_ALPHA, K_ONE_MINUS_SRC_ALPHA);
    uint16_t cnt = REG_DISP3DCNT;
    gl_Enable(K_ALPHA_TEST);
    gl_AlphaFunc(K_GREATER, (cnt & DISP3DCNT_ALPHA_TEST) ? (REG_ALPHA_TEST_REF & 31) / 31.0f : 0.0f);

    uint32_t clear = REG_CLEAR_COLOR;
    float clearDepth = (float)((REG_CLEAR_DEPTH & 0x7fff) * 0x200 + 0x1ff) / 16777216.0f;
    gl_DepthMask(1);
    gl_ClearColor((clear & 31) / 31.0f, ((clear >> 5) & 31) / 31.0f, ((clear >> 10) & 31) / 31.0f,
                  ((clear >> 16) & 31) / 31.0f);
    gl_ClearDepth(clearDepth);
    if (sComposite) {
        gl_Enable(K_SCISSOR_TEST);
        gl_Scissor(sViewBox[0], sViewBox[1], sViewBox[2], sViewBox[3]);
        gl_Clear(((clear >> 16) & 31) ? K_COLOR_BUFFER_BIT | K_DEPTH_BUFFER_BIT : K_DEPTH_BUFFER_BIT);
        // The 2D renderer sets its own arrays between renders
        gl_VertexPointer(4, K_FLOAT, sizeof(GlVertex), &sVertices[0].x);
        gl_TexCoordPointer(2, K_FLOAT, sizeof(GlVertex), &sVertices[0].s);
        gl_ColorPointer(4, K_UNSIGNED_BYTE, sizeof(GlVertex), &sVertices[0].r);
    } else {
        gl_Clear(K_COLOR_BUFFER_BIT | K_DEPTH_BUFFER_BIT);
    }
    sStateValid = false;
}

static void DrawList(const Gpu3dPolygonList *list) {
    static int order[GPU3D_MAX_POLYGONS];
    static float top[GPU3D_MAX_POLYGONS];
    int translucent = 0;

    sFrame++;
    if (!sHeld) {
        ReadRegs();
        FindSlots();
    }
    Begin();
    sVertexCount = sIndexCount = sBatchStart = 0;
    for (int i = 0; i < list->count; i++) {
        const Gpu3dPolygon *p = &list->polygons[i];
        if (p->translucent) {
            order[translucent++] = i;
        } else {
            AddPolygon(p, list->wBuffer);
        }
    }
    if (!list->manualSort) {
        for (int i = 0; i < translucent; i++) {
            top[i] = TopY(&list->polygons[order[i]]);
        }
        // By their topmost line, keeping the order given among equals
        for (int i = 1; i < translucent; i++) {
            int index = order[i];
            float y = top[i];
            int j = i - 1;
            while (j >= 0 && top[j] > y) {
                order[j + 1] = order[j];
                top[j + 1] = top[j];
                j--;
            }
            order[j + 1] = index;
            top[j + 1] = y;
        }
    }
    sSameIdOverlaps = SameIdOverlaps(list, order, translucent);
    if (sSameIdOverlaps) {
        FlushBatch();
        gl_ClearStencil(0);
        gl_Clear(K_STENCIL_BUFFER_BIT);
    }
    for (int i = 0; i < translucent; i++) {
        AddPolygon(&list->polygons[order[i]], list->wBuffer);
    }
    FlushBatch();
    if (sSameIdOverlaps) {
        gl_Disable(K_STENCIL_TEST);
        sSameIdOverlaps = false;
        g_dos_gl_stencil_frames++;
    }
}

// ---- The renderer --------------------------------------------------------------------------------------------
static const Gpu3dPolygonList *sList;
static bool sPending;
static uint32_t sOutput[HEIGHT][WIDTH];
static uint8_t sPixels[WIDTH * 4 * HEIGHT * 4 * 4];

static double Now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void GlRender(const Gpu3dPolygonList *list) {
    double t0 = Now();
    sList = list;
    DrawList(list);
    sPending = true;
    g_dos_gl_stats[0]++;
    g_dos_gl_issue_seconds += Now() - t0;
}

static void GlRenderAgain(const Gpu3dPolygonList *list) { GlRender(list); }

static void ReadBack(void) {
    int w = WIDTH * sScale, h = HEIGHT * sScale;
    gl_PixelStorei(K_PACK_ALIGNMENT, 1);
    // OpenGL's rows count up from the bottom of the window
    gl_ReadPixels(0, WINDOW_H - h, w, h, K_RGBA, K_UNSIGNED_BYTE, sPixels);
    for (int y = 0; y < HEIGHT; y++) {
        int row = h - 1 - (y * sScale + sScale / 2);
        const uint8_t *src = sPixels + (size_t)row * w * 4;
        for (int x = 0; x < WIDTH; x++) {
            const uint8_t *p = src + (size_t)(x * sScale + sScale / 2) * 4;
            uint32_t r = (p[0] * 31 + 127) / 255, g = (p[1] * 31 + 127) / 255, b = (p[2] * 31 + 127) / 255;
            uint32_t a = (p[3] * 31 + 127) / 255;
            sOutput[y][x] = r | g << 5 | b << 10 | a << 16;
        }
    }
}

static void GlFinish(void) {
    if (!sPending) {
        return;
    }
    sPending = false;
    if (sComposite) {
        return;
    }
    if (!sReadback) {
        Swap();
        return;
    }
    if (sBackend == 1) {
        // Pinedra's reads see the frame before while depth is in use: the frame once more, then read
        unsigned long long saved[4];
        memcpy(saved, g_dos_gl_stats, sizeof saved);
        Swap();
        DrawList(sList);
        ReadBack();
        Swap();
        memcpy(g_dos_gl_stats, saved, sizeof saved);
    } else {
        ReadBack();
        Swap();
    }
}

static const uint32_t *GlLine(int y) { return sOutput[y]; }

static const Gpu3dRenderer sGl = {GlRender, GlRenderAgain, GlFinish, GlLine};

// ---- Shared with the 2D renderer (port/gl2d) -------------------------------------------------------------------
void dos_gl3d_set_composite(int on) { sComposite = on != 0; }
// Composite mode: the screen's top left in the window, its scale, and the scissor box as glScissor takes it
void dos_gl3d_set_view(float x, float y, float kx, float ky, const int box[4]) {
    sViewX = x;
    sViewY = y;
    sViewKx = kx;
    sViewKy = ky;
    memcpy(sViewBox, box, sizeof sViewBox);
}
// Composite mode: draws a list of polygons into the view now
void dos_gl3d_draw(const Gpu3dPolygonList *list) {
    GlRender(list);
    GlFinish();
}
// A new frame: the whole window black, and the coordinates both renderers draw in
void dos_gl_frame_start(void) {
    SetMatrices();
    gl_Disable(K_SCISSOR_TEST);
    gl_ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl_Clear(K_COLOR_BUFFER_BIT);
}
// Before pc_gpu3d_gl_init: use the context another file opened, through its GL calls
void dos_gl_adopt(void *(*proc)(const char *)) { sAdopted = proc; }
void *dos_gl_proc(const char *name) {
    return sAdopted != NULL ? sAdopted(name) : sBackend == 1 ? GetPinedra(sLib, name) : sBackend == 2 ? (void *)SDL_GL_GetProcAddress(name) : NULL;
}
void dos_gl_swap(void) { Swap(); }
int dos_gl_scale(void) { return sScale; }
int dos_gl_window_vertices(void) { return sWindowVertices; }
int dos_gl_backend(void) { return sBackend; }
void dos_gl_window_size(int *w, int *h) {
    *w = WINDOW_W;
    *h = WINDOW_H;
}

const Gpu3dRenderer *pc_gpu3d_gl_init(void) {
    const char *backend = getenv("DOS_GL_BACKEND");
    const char *scale = getenv("DOS_GL_SCALE");
    const char *readback = getenv("DOS_GL_READBACK");
    sScale = scale ? SDL_clamp(atoi(scale), 1, 2) : 1;
    sReadback = !(readback && *readback == '0');
    bool ok = false;
    sViewKx = sViewKy = (float)sScale;
    sViewBox[1] = WINDOW_H - HEIGHT * sScale;
    sViewBox[2] = WIDTH * sScale;
    sViewBox[3] = HEIGHT * sScale;
    if (sAdopted != NULL) {
#define GL_LOAD_ADOPTED(ret, name, args)                                                                              \
    if ((*(void **)&gl_##name = sAdopted("gl" #name)) == NULL) {                                                      \
        fprintf(stderr, "[gl3d] no gl" #name "\n");                                                                   \
        return NULL;                                                                                                  \
    }
        GL_FUNCS(GL_LOAD_ADOPTED)
        *(void **)&gl_WindowOriginPND = sAdopted("glWindowOriginPND");
        sBackend = 1;
        ok = true;
    } else if (backend == NULL || strcmp(backend, "pinedra") == 0) {
        ok = OpenPinedra();
        sBackend = ok ? 1 : 0;
    }
    if (!ok && (backend == NULL || strcmp(backend, "sdl") == 0)) {
        ok = OpenSdl();
        sBackend = ok ? 2 : 0;
    }
    if (!ok) {
        return NULL;
    }
    const char *ext = (const char *)gl_GetString(K_EXTENSIONS);
    sWindowVertices = sBackend == 1 && ext && strstr(ext, "GL_PND_window_vertices") && gl_WindowOriginPND;
    gl_EnableClientState(K_VERTEX_ARRAY);
    gl_EnableClientState(K_COLOR_ARRAY);
    gl_EnableClientState(K_TEXTURE_COORD_ARRAY);
    gl_VertexPointer(4, K_FLOAT, sizeof(GlVertex), &sVertices[0].x);
    gl_TexCoordPointer(2, K_FLOAT, sizeof(GlVertex), &sVertices[0].s);
    gl_ColorPointer(4, K_UNSIGNED_BYTE, sizeof(GlVertex), &sVertices[0].r);
    gl_PixelStorei(K_UNPACK_ALIGNMENT, 4);
    if (sWindowVertices) {
        gl_Enable(K_WINDOW_VERTICES_PND);
        gl_WindowOriginPND(K_UPPER_LEFT);
    }
    fprintf(stderr, "[gl3d] %s: %s / %s, window vertices %s, scale %d, readback %s\n",
            sBackend == 1 ? "pinedra" : "sdl", gl_GetString(K_RENDERER), gl_GetString(K_VERSION),
            sWindowVertices ? "on" : "off", sScale, sReadback ? "on" : "off");
    g_dos_gl_ready = 1;
    return &sGl;
}
