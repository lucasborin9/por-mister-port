// dos-mister: the DS's two 2D engines drawn by a fixed-function OpenGL 1.x GPU (Pinedra on the MiSTer).
//
// The DS's 2D engines compose each scanline from up to four BG layers and 128 OBJs in VRAM. A CPU model of that
// redraws every pixel of both screens every frame, ~25 ms a frame on the MiSTer's A9. Here the GPU draws them:
// - each text BG layer is kept as textures of 128 x 128 pixels (pages: Pinedra takes small whole textures fastest).
//   A tile is decoded again only when its map entry, characters or palette changed, and only pages on the screen are
//   looked at; pages with nothing in them aren't drawn. Scrolling moves the quads
// - each OBJ is decoded once into an atlas of sprites, kept while its characters and palette stay the same, and
//   drawn as a quad (flips by texture coordinates, affine OBJs by transforming the quad's corners)
// - what changed is found by comparing the 1 KiB pieces of VRAM a drawn tile lies in with a copy, once a frame each
// - the layers go back to front by the DS's priorities (BGs of a priority under its OBJs, lower OAM index on top),
//   with the 3D layer drawn at BG0's place into the same framebuffer by port/gl3d/gpu3d_gl.c (composite mode)
// - colour 0 is transparent (alpha test); the backdrop is palette colour 0
// - windows 0 and 1 cut the screen into rectangles; a layer that shows in only some is drawn in each, scissored
// - alpha blending (BLDCNT effect 1) for semi-transparent OBJs and first-target layers, over whatever is below
// - fades (BLDCNT 2 and 3) of the whole picture and master brightness as a white or black quad over the screen
// What it doesn't draw, g2gl_unsupported tells (the host then draws that screen in software): affine and extended
// BGs, bitmap OBJs, the OBJ window, mosaic, fades of some layers only, windows that turn a blend or fade off.
#include "gpu2d_gl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void *dos_gl_proc(const char *name);
void dos_gl_window_size(int *w, int *h);

enum {
    K_ZERO = 0,
    K_ONE = 1,
    K_TRIANGLES = 0x0004,
    K_GREATER = 0x0204,
    K_SRC_ALPHA = 0x0302,
    K_ONE_MINUS_SRC_ALPHA = 0x0303,
    K_CULL_FACE = 0x0B44,
    K_DEPTH_TEST = 0x0B71,
    K_ALPHA_TEST = 0x0BC0,
    K_BLEND = 0x0BE2,
    K_SCISSOR_TEST = 0x0C11,
    K_TEXTURE_2D = 0x0DE1,
    K_UNSIGNED_BYTE = 0x1401,
    K_UNSIGNED_SHORT = 0x1403,
    K_FLOAT = 0x1406,
    K_RGBA = 0x1908,
    K_MODULATE = 0x2100,
    K_TEXTURE_ENV_MODE = 0x2200,
    K_TEXTURE_ENV = 0x2300,
    K_NEAREST = 0x2600,
    K_TEXTURE_MAG_FILTER = 0x2800,
    K_TEXTURE_MIN_FILTER = 0x2801,
    K_TEXTURE_WRAP_S = 0x2802,
    K_TEXTURE_WRAP_T = 0x2803,
    K_COLOR_BUFFER_BIT = 0x4000,
    K_CLAMP_TO_EDGE = 0x812F,
};

#define G2_FUNCS(X)                                                                                                   \
    X(void, Enable, (unsigned))                                                                                       \
    X(void, Disable, (unsigned))                                                                                      \
    X(void, BlendFunc, (unsigned, unsigned))                                                                          \
    X(void, AlphaFunc, (unsigned, float))                                                                             \
    X(void, BindTexture, (unsigned, unsigned))                                                                        \
    X(void, GenTextures, (int, unsigned *))                                                                           \
    X(void, TexParameteri, (unsigned, unsigned, int))                                                                 \
    X(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))                        \
    X(void, TexSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))                     \
    X(void, TexEnvi, (unsigned, unsigned, int))                                                                       \
    X(void, VertexPointer, (int, unsigned, int, const void *))                                                        \
    X(void, TexCoordPointer, (int, unsigned, int, const void *))                                                      \
    X(void, ColorPointer, (int, unsigned, int, const void *))                                                         \
    X(void, DrawElements, (unsigned, int, unsigned, const void *))                                                    \
    X(void, Scissor, (int, int, int, int))                                                                            \
    X(void, Clear, (unsigned))                                                                                        \
    X(void, ClearColor, (float, float, float, float))
#define G2_DECLARE(ret, name, args) static ret(*gl_##name) args;
G2_FUNCS(G2_DECLARE)

G2glStats g_g2gl_stats;
static int sWindowW, sWindowH;
static bool sAlwaysDecode;
static unsigned sPictureTex[2];

static double Now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static inline uint32_t Rgba(uint16_t c) {
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | 0xFFu << 24;
}

// ---- What changed ----------------------------------------------------------------------------------------------
// Each 1 KiB of VRAM, and each row of 16 colours, has the number of the draw that found it changed. What was decoded
// from it carries the number of the draw that decoded it, and is stale when that is lower.
enum { R_BG, R_OBJ, R_BGEXT, R_OBJEXT, R_COUNT };
static const uint32_t kRegionSize[2][R_COUNT] = {{0x80000, 0x40000, 0x8000, 0x2000},
                                                 {0x20000, 0x20000, 0x8000, 0x2000}};
static uint8_t *sCopy[2][R_COUNT];
static const uint8_t *sMemory[2][R_COUNT];
static uint32_t sVersion[2][R_COUNT][512], sLooked[2][R_COUNT][512];
static uint32_t sNow; // the draw's number, one more for each engine and frame
static uint8_t sPalCopy[2][0x400];
static uint32_t sPalVersion[2][32], sPalNewest[2][2]; // rows; the newest of the BGs' 16 and of the OBJs' 16
static uint32_t sLut[2][512];                         // BG then OBJ palette as RGBA

static inline uint32_t Version(int engine, int region, uint32_t address) {
    const uint32_t c = (address & (kRegionSize[engine][region] - 1)) >> 10;
    if (sLooked[engine][region][c] != sNow) {
        sLooked[engine][region][c] = sNow;
        const uint8_t *now = sMemory[engine][region] + (c << 10);
        uint8_t *copy = sCopy[engine][region] + (c << 10);
        if (memcmp(now, copy, 1024) != 0) {
            memcpy(copy, now, 1024);
            sVersion[engine][region][c] = sNow;
        }
    }
    return sVersion[engine][region][c];
}

static void LookAtPalette(int engine, const uint8_t *pal) {
    for (int row = 0; row < 32; row++) {
        const uint8_t *now = pal + row * 32;
        if (sPalVersion[engine][row] != 0 && memcmp(now, sPalCopy[engine] + row * 32, 32) == 0) {
            continue;
        }
        memcpy(sPalCopy[engine] + row * 32, now, 32);
        sPalVersion[engine][row] = sPalNewest[engine][row >> 4] = sNow;
        for (int i = 0; i < 16; i++) {
            sLut[engine][row * 16 + i] = Rgba((uint16_t)(now[i * 2] | now[i * 2 + 1] << 8));
        }
    }
}

// ---- Quads -----------------------------------------------------------------------------------------------------
typedef struct G2Vertex {
    float x, y, z, w;
    float s, t;
    uint8_t r, g, b, a;
} G2Vertex;

#define MAX_QUADS 1024
static G2Vertex sV[MAX_QUADS * 4];
static uint16_t sI[MAX_QUADS * 6];
static int sQuads;
static unsigned sBound; // texture bound, 0 none
static int sBlend;      // 0 off, 1 source x alpha added, 2 the usual alpha, 3 the destination x (1 - alpha) alone
static bool sTextured;

static void Flush(void) {
    if (sQuads > 0) {
        gl_DrawElements(K_TRIANGLES, sQuads * 6, K_UNSIGNED_SHORT, sI);
        g_g2gl_stats.draws++;
    }
    sQuads = 0;
}

static void UseTexture(unsigned tex) {
    if (tex != sBound) {
        Flush();
        gl_BindTexture(K_TEXTURE_2D, tex);
        sBound = tex;
    }
}

static void UseBlend(int blend) {
    if (blend == sBlend) {
        return;
    }
    Flush();
    if (blend == 0) {
        gl_Disable(K_BLEND);
    } else {
        if (sBlend == 0) {
            gl_Enable(K_BLEND);
        }
        gl_BlendFunc(blend == 3 ? K_ZERO : K_SRC_ALPHA, blend == 1 ? K_ONE : K_ONE_MINUS_SRC_ALPHA);
    }
    sBlend = blend;
}

// Corners in order top left, top right, bottom right, bottom left; texture coordinates likewise
static void Quad(const float *xy, const float *st, uint8_t gray, uint8_t alpha) {
    if (sQuads == MAX_QUADS) {
        Flush();
    }
    G2Vertex *v = &sV[sQuads * 4];
    for (int k = 0; k < 4; k++) {
        v[k] = (G2Vertex){xy[k * 2], xy[k * 2 + 1], 0.0f, 1.0f, st[k * 2], st[k * 2 + 1], gray, gray, gray, alpha};
    }
    sQuads++;
}

static void Rect(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1, uint8_t alpha) {
    const float xy[8] = {x0, y0, x1, y0, x1, y1, x0, y1};
    const float st[8] = {s0, t0, s1, t0, s1, t1, s0, t1};
    Quad(xy, st, 255, alpha);
}

// ---- The part of the window drawn to ---------------------------------------------------------------------------
static G2glRect sRect;
static float sKx, sKy;
static int sBox[4]; // the scissor box, as glScissor takes it

static void Place(const G2glRect *rect) {
    sRect = *rect;
    sKx = rect->w / 256.0f;
    sKy = rect->h / 192.0f;
    sBox[2] = -1;
}

// A side at the DS's column or line at, from the window's origin, k times as large, put on a whole pixel of the window; in
// *inside how far into the DS's pixels it then is, with a tenth more. At 2.5 times half the sides fall in the middle of a
// window pixel: Pinedra, with two samples a pixel and the texture at its middle, mixed both sides there, one of them read
// past its end, and mirrored sprites began with the texel before them. Thin lines, both
static float Side(float origin, float k, float at, float *inside) {
    const float side = ceilf(origin + at * k - 0.5f);
    *inside = (side - origin) / k - at + 0.1f;
    return side;
}

// A rectangle of the DS's screen with its texture texel for pixel, s0 to s1 and t0 to t1, inv the size of a texel
static void Sides(float x, float y, float w, float h, float inv, float *xy, float *s0, float *t0, float *s1, float *t1) {
    float in[4];
    const float l = Side(sRect.x, sKx, x, &in[0]), r = Side(sRect.x, sKx, x + w, &in[1]);
    const float t = Side(sRect.y, sKy, y, &in[2]), b = Side(sRect.y, sKy, y + h, &in[3]);
    const float ws = *s1 > *s0 ? inv : -inv, wt = *t1 > *t0 ? inv : -inv;
    *s0 += in[0] * ws, *s1 += in[1] * ws;
    *t0 += in[2] * wt, *t1 += in[3] * wt;
    const float out[8] = {l, t, r, t, r, b, l, b};
    memcpy(xy, out, sizeof out);
}

// The window pixels whose centres lie in columns x0 to x1 and lines y0 to y1 of the DS's screen
static void SetBox(int x0, int y0, int x1, int y1) {
    const int l = (int)ceilf(sRect.x + (float)x0 * sKx - 0.5f), r = (int)ceilf(sRect.x + (float)x1 * sKx - 0.5f);
    const int t = (int)ceilf(sRect.y + (float)y0 * sKy - 0.5f), b = (int)ceilf(sRect.y + (float)y1 * sKy - 0.5f);
    const int box[4] = {l, sWindowH - b, r - l, b - t};
    if (memcmp(box, sBox, sizeof box) != 0) {
        Flush();
        memcpy(sBox, box, sizeof box);
        gl_Scissor(box[0], box[1], box[2], box[3]);
    }
}

// The 2D state, again after the 3D layer drew with its own
static void Begin2d(void) {
    gl_Disable(K_DEPTH_TEST);
    gl_Disable(K_CULL_FACE);
    gl_Enable(K_ALPHA_TEST);
    gl_AlphaFunc(K_GREATER, 0.0f);
    gl_Enable(K_TEXTURE_2D);
    gl_TexEnvi(K_TEXTURE_ENV, K_TEXTURE_ENV_MODE, K_MODULATE);
    gl_Disable(K_BLEND);
    gl_Enable(K_SCISSOR_TEST);
    gl_Scissor(sBox[0], sBox[1], sBox[2], sBox[3]);
    gl_VertexPointer(4, K_FLOAT, sizeof(G2Vertex), &sV[0].x);
    gl_TexCoordPointer(2, K_FLOAT, sizeof(G2Vertex), &sV[0].s);
    gl_ColorPointer(4, K_UNSIGNED_BYTE, sizeof(G2Vertex), &sV[0].r);
    sBound = 0;
    sBlend = 0;
    sTextured = true;
}

// The whole box in one grey, blended over what is there
static void Cover(uint8_t gray, uint8_t alpha) {
    const float x1 = sRect.x + sRect.w, y1 = sRect.y + sRect.h;
    const float xy[8] = {sRect.x, sRect.y, x1, sRect.y, x1, y1, sRect.x, y1}, st[8] = {0};
    Flush();
    gl_Disable(K_TEXTURE_2D);
    sTextured = false;
    UseBlend(2);
    Quad(xy, st, gray, alpha);
    Flush();
    UseBlend(0);
    gl_Enable(K_TEXTURE_2D);
    sTextured = true;
}

static void MasterBright(uint16_t value) {
    const int mode = value >> 14;
    const int f = (value & 31) > 16 ? 16 : (value & 31);
    if ((mode == 1 || mode == 2) && f > 0) {
        Cover(mode == 1 ? 255 : 0, (uint8_t)(f * 255 / 16));
    }
}

// How a first-target pixel mixes: EVA and EVB out of 16
typedef struct Mix {
    bool on;
    int eva, evb;
} Mix;

static Mix MixOf(const G2glEngine *e, bool on) {
    const int a = e->bldalpha & 31, b = (e->bldalpha >> 8) & 31;
    Mix m = {on, a > 16 ? 16 : a, b > 16 ? 16 : b};
    m.on = on && !(m.eva == 16 && m.evb == 0);
    return m;
}

// ---- BG layers -------------------------------------------------------------------------------------------------
#define PAGE 128 // a page's side in pixels: 16 tiles
typedef struct Page {
    unsigned tex;
    uint32_t *pixels;
    uint32_t stamp[256]; // the draw that decoded each tile, 0 never
    uint16_t entry[256];
    bool solid[256]; // the tile has any pixel
    int solids;
} Page;
typedef struct Layer {
    int w, h;
    uint32_t key, mapBase, charBase;
    Page page[16];
} Layer;
static Layer sLayer[2][4];
static uint32_t sPixels[256 * 256];

static bool IsText(int mode, int bg) {
    return bg < 2 || (bg == 2 && (mode == 0 || mode == 1 || mode == 3)) || (bg == 3 && mode == 0);
}

static bool DecodeTile(uint32_t *out, const uint8_t *chars, bool c256, const uint32_t *palette, uint32_t entry) {
    const bool hf = (entry & 0x400) != 0, vf = (entry & 0x800) != 0;
    uint32_t any = 0;
    for (int py = 0; py < 8; py++) {
        uint32_t *o = out + py * PAGE;
        const int row = vf ? 7 - py : py;
        for (int px = 0; px < 8; px++) {
            uint32_t idx;
            if (c256) {
                idx = chars[row * 8 + px];
            } else {
                const uint8_t byte = chars[row * 4 + (px >> 1)];
                idx = (px & 1) ? byte >> 4 : byte & 15;
            }
            any |= idx;
            o[hf ? 7 - px : px] = idx ? palette[idx] : 0;
        }
    }
    return any != 0;
}

static void UploadPage(Page *p) {
    Flush();
    const bool first = p->tex == 0;
    if (first) {
        gl_GenTextures(1, &p->tex);
    }
    gl_BindTexture(K_TEXTURE_2D, p->tex);
    sBound = p->tex;
    if (first) {
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, K_CLAMP_TO_EDGE);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, K_CLAMP_TO_EDGE);
    }
    gl_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, PAGE, PAGE, 0, K_RGBA, K_UNSIGNED_BYTE, p->pixels);
    g_g2gl_stats.pageUploads++;
}

// Brings a page of a layer up to date. False when it has nothing to show
static bool PreparePage(int engine, const G2glEngine *e, int bg, Layer *l, int px, int py) {
    Page *p = &l->page[py * 4 + px];
    const uint16_t cnt = e->bgcnt[bg];
    const uint32_t mask = e->bgSize - 1;
    const bool c256 = (cnt & 0x80) != 0, ext = c256 && (e->dispcnt & (1u << 30));
    const uint32_t extBase = (uint32_t)(bg < 2 && (cnt & 0x2000) ? bg + 2 : bg) * 0x2000;
    static uint32_t extLut[256];
    bool changed = false;
    double t0 = 0;
    for (int ty = 0; ty < 16; ty++) {
        const int mx = px * 16, my = py * 16 + ty;
        const uint32_t ma = l->mapBase + (uint32_t)(((mx >> 5) + (my >> 5) * (l->w >> 8)) * 0x800) +
                            (uint32_t)(((my & 31) * 32 + (mx & 31)) * 2);
        const uint16_t *map = (const uint16_t *)(const void *)(e->bg + (ma & mask));
        for (int tx = 0; tx < 16; tx++) {
            const int cell = ty * 16 + tx;
            const uint16_t entry = map[tx];
            const uint32_t pal = entry >> 12;
            const uint32_t ta = (l->charBase + (entry & 0x3ffu) * (c256 ? 64 : 32)) & mask;
            const uint32_t stamp = p->stamp[cell];
            const uint32_t chars = Version(engine, R_BG, ta);
            const uint32_t colours = ext    ? Version(engine, R_BGEXT, extBase + pal * 512)
                                     : c256 ? sPalNewest[engine][0]
                                            : sPalVersion[engine][pal];
            if (stamp != 0 && p->entry[cell] == entry && chars <= stamp && colours <= stamp && !sAlwaysDecode) {
                continue;
            }
            if (!changed) {
                changed = true;
                t0 = Now();
                if (p->pixels == NULL && (p->pixels = calloc(PAGE * PAGE, 4)) == NULL) {
                    return false;
                }
            }
            const uint32_t *palette = c256 ? sLut[engine] : sLut[engine] + pal * 16;
            if (ext) {
                const uint8_t *src = e->bgExt + extBase + pal * 512;
                for (int i = 0; i < 256; i++) {
                    extLut[i] = Rgba((uint16_t)(src[i * 2] | src[i * 2 + 1] << 8));
                }
                palette = extLut;
            }
            const bool solid = DecodeTile(p->pixels + (size_t)ty * 8 * PAGE + tx * 8, e->bg + ta, c256, palette, entry);
            p->solids += (int)solid - (int)p->solid[cell];
            p->solid[cell] = solid;
            p->entry[cell] = entry;
            p->stamp[cell] = sNow;
            g_g2gl_stats.tileDecodes++;
        }
    }
    if (changed) {
        if (p->solids > 0) {
            UploadPage(p);
        }
        g_g2gl_stats.decodeSeconds += Now() - t0;
    }
    return p->solids > 0;
}

// The pages of a layer that show on the screen, and where each goes in DS pixels
typedef struct Pages {
    int count;
    struct {
        unsigned tex;
        float x, y;
    } at[12];
} Pages;

static void PrepareLayer(int engine, const G2glEngine *e, int bg, Pages *out) {
    Layer *l = &sLayer[engine][bg];
    const uint16_t cnt = e->bgcnt[bg];
    const uint32_t d = e->dispcnt;
    static const int kW[4] = {256, 512, 256, 512}, kH[4] = {256, 256, 512, 512};
    uint32_t mapBase = (uint32_t)((cnt >> 8) & 31) * 0x800, charBase = (uint32_t)((cnt >> 2) & 15) * 0x4000;
    if (engine == 0) {
        mapBase += ((d >> 27) & 7) * 0x10000;
        charBase += ((d >> 24) & 7) * 0x10000;
    }
    const uint32_t key = 1u | (uint32_t)(cnt & 0xe080) | (d & (1u << 30));
    if (l->key != key || l->mapBase != mapBase || l->charBase != charBase) {
        l->key = key;
        l->mapBase = mapBase;
        l->charBase = charBase;
        l->w = kW[cnt >> 14];
        l->h = kH[cnt >> 14];
        for (int i = 0; i < 16; i++) {
            memset(l->page[i].stamp, 0, sizeof l->page[i].stamp);
        }
    }
    const int x = e->bgx[bg] & (l->w - 1), y = e->bgy[bg] & (l->h - 1);
    out->count = 0;
    for (int wy = y & ~(PAGE - 1); wy < y + 192; wy += PAGE) {
        for (int wx = x & ~(PAGE - 1); wx < x + 256; wx += PAGE) {
            const int px = (wx & (l->w - 1)) / PAGE, py = (wy & (l->h - 1)) / PAGE;
            if (PreparePage(engine, e, bg, l, px, py)) {
                out->at[out->count].tex = l->page[py * 4 + px].tex;
                out->at[out->count].x = (float)(wx - x);
                out->at[out->count].y = (float)(wy - y);
                out->count++;
            }
        }
    }
}

static void DrawPages(const Pages *p, uint8_t alpha) {
    for (int i = 0; i < p->count; i++) {
        const float x = p->at[i].x, y = p->at[i].y;
        UseTexture(p->at[i].tex);
        float xy[8], s0 = 0, t0 = 0, s1 = 1, t1 = 1;
        Sides(x, y, PAGE, PAGE, 1.0f / PAGE, xy, &s0, &t0, &s1, &t1);
        const float st[8] = {s0, t0, s1, t0, s1, t1, s0, t1};
        Quad(xy, st, 255, alpha);
    }
}

static void DrawLayer(const Pages *p, Mix mix) {
    if (!mix.on) {
        UseBlend(0);
        DrawPages(p, 255);
        return;
    }
    if (mix.eva + mix.evb == 16) {
        UseBlend(2);
    } else {
        if (mix.evb < 16) {
            UseBlend(3);
            DrawPages(p, (uint8_t)((16 - mix.evb) * 255 / 16));
        }
        UseBlend(1);
    }
    if (mix.eva > 0) {
        DrawPages(p, (uint8_t)(mix.eva * 255 / 16));
    }
    UseBlend(0);
}

// ---- OBJs ------------------------------------------------------------------------------------------------------
#define ATLAS 512
#define ATLASES 4
#define SPRITE_SLOTS 4096 // hash table, a power of two
typedef struct Sprite {
    uint32_t key;   // 0 free
    uint32_t stamp; // the draw that decoded it
    uint16_t page, x, y, w, h;
    bool solid;
} Sprite;
static Sprite sSprites[SPRITE_SLOTS];
static int sSpriteCount;
static unsigned sAtlasTex[ATLASES];
static int sShelfX[ATLASES], sShelfY[ATLASES], sShelfH[ATLASES];

static const uint8_t kObjW[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
static const uint8_t kObjH[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};

static inline uint32_t SlotOf(uint32_t key) { return (key * 0x9E3779B1u) >> 20; }

static void FlushSprites(void) {
    Flush();
    memset(sSprites, 0, sizeof sSprites);
    sSpriteCount = 0;
    memset(sShelfX, 0, sizeof sShelfX);
    memset(sShelfY, 0, sizeof sShelfY);
    memset(sShelfH, 0, sizeof sShelfH);
}

static bool Allocate(int w, int h, Sprite *s) {
    for (int p = 0; p < ATLASES; p++) {
        int sx = sShelfX[p], sy = sShelfY[p], sh = sShelfH[p];
        if (sx + w > ATLAS) {
            sx = 0;
            sy += sh;
            sh = 0;
        }
        if (sy + h > ATLAS) {
            continue;
        }
        s->page = (uint16_t)p;
        s->x = (uint16_t)sx;
        s->y = (uint16_t)sy;
        s->w = (uint16_t)w;
        s->h = (uint16_t)h;
        sShelfX[p] = sx + w;
        sShelfY[p] = sy;
        sShelfH[p] = h > sh ? h : sh;
        return true;
    }
    return false;
}

static const Sprite *SpriteFor(int engine, const G2glEngine *e, uint16_t a0, uint16_t a1, uint16_t a2) {
    const int shape = (a0 >> 14) & 3, size = (a1 >> 14) & 3;
    const int w = kObjW[shape][size], h = kObjH[shape][size];
    const bool c256 = (a0 & 0x2000) != 0, ext = c256 && (e->dispcnt & (1u << 31));
    const uint32_t tile = a2 & 0x3ff, pal = a2 >> 12;
    const uint32_t mapping = (e->dispcnt >> 4) & 1, boundary = mapping ? (e->dispcnt >> 20) & 3 : 0;
    const uint32_t key = (uint32_t)engine | tile << 1 | (uint32_t)shape << 11 | (uint32_t)size << 13 |
                         (uint32_t)c256 << 15 | (c256 && !ext ? 0 : pal) << 16 | (uint32_t)ext << 20 | mapping << 21 |
                         boundary << 22 | 1u << 24;
    // Where its tiles are, and when they or their colours last changed
    const uint32_t mask = e->objSize - 1, tileBytes = c256 ? 64 : 32;
    const uint32_t base = tile * (32u << boundary), rowBytes = (uint32_t)(w / 8) * tileBytes;
    const uint32_t rowStride = mapping ? rowBytes : 32 * 32;
    uint32_t newest = ext    ? Version(engine, R_OBJEXT, pal * 512)
                      : c256 ? sPalNewest[engine][1]
                             : sPalVersion[engine][16 + pal];
    for (int ty = 0; ty < h / 8; ty++) {
        const uint32_t row = base + (uint32_t)ty * rowStride;
        for (uint32_t c = row >> 10; c <= (row + rowBytes - 1) >> 10; c++) {
            const uint32_t v = Version(engine, R_OBJ, c << 10);
            newest = v > newest ? v : newest;
        }
    }
    uint32_t slot = SlotOf(key);
    while (sSprites[slot].key != 0 && sSprites[slot].key != key) {
        slot = (slot + 1) & (SPRITE_SLOTS - 1);
    }
    Sprite *s = &sSprites[slot];
    if (s->key == key && newest <= s->stamp && !sAlwaysDecode) {
        return s;
    }
    double t0 = Now();
    Flush(); // quads already batched may sample this place in the atlas
    if (s->key == 0) {
        if (sSpriteCount >= SPRITE_SLOTS / 2 || !Allocate(w, h, s)) {
            FlushSprites();
            s = &sSprites[SlotOf(key)];
            if (!Allocate(w, h, s)) {
                return NULL;
            }
        }
        s->key = key;
        sSpriteCount++;
    }
    static uint32_t extLut[256];
    const uint32_t *p = sLut[engine] + 256 + (c256 ? 0 : pal * 16);
    if (ext) {
        const uint8_t *src = e->objExt + pal * 512;
        for (int i = 0; i < 256; i++) {
            extLut[i] = Rgba((uint16_t)(src[i * 2] | src[i * 2 + 1] << 8));
        }
        p = extLut;
    }
    uint32_t any = 0;
    for (int ty = 0; ty < h / 8; ty++) {
        for (int tx = 0; tx < w / 8; tx++) {
            const uint32_t ta = base + (uint32_t)ty * rowStride + (uint32_t)tx * tileBytes;
            for (int py = 0; py < 8; py++) {
                uint32_t *o = sPixels + (size_t)(ty * 8 + py) * w + tx * 8;
                for (int px = 0; px < 8; px++) {
                    uint32_t idx;
                    if (c256) {
                        idx = e->obj[(ta + (uint32_t)(py * 8 + px)) & mask];
                    } else {
                        const uint8_t byte = e->obj[(ta + (uint32_t)(py * 4 + (px >> 1))) & mask];
                        idx = (px & 1) ? byte >> 4 : byte & 15;
                    }
                    any |= idx;
                    o[px] = idx ? p[idx] : 0;
                }
            }
        }
    }
    s->stamp = sNow;
    s->solid = any != 0;
    if (s->solid) {
        gl_BindTexture(K_TEXTURE_2D, sAtlasTex[s->page]);
        sBound = sAtlasTex[s->page];
        gl_TexSubImage2D(K_TEXTURE_2D, 0, s->x, s->y, w, h, K_RGBA, K_UNSIGNED_BYTE, sPixels);
    }
    g_g2gl_stats.spriteDecodes++;
    g_g2gl_stats.decodeSeconds += Now() - t0;
    return s;
}

typedef struct ObjList {
    uint8_t index[128];
    int count;
} ObjList;

static inline uint16_t OamHalf(const uint8_t *oam, int at) { return (uint16_t)(oam[at] | oam[at + 1] << 8); }
static bool Hidden(uint16_t a0) { return (a0 & 0x300) == 0x200; }

// Where an OBJ goes on the DS's screen: its left and top, and the size of its box
static void ObjBox(uint16_t a0, uint16_t a1, int *x, int *y, int *w, int *h) {
    const int shape = (a0 >> 14) & 3, size = (a1 >> 14) & 3, twice = (a0 & 0x300) == 0x300 ? 2 : 1;
    *w = kObjW[shape][size] * twice;
    *h = kObjH[shape][size] * twice;
    *x = a1 & 0x1ff;
    if (*x >= 256) {
        *x -= 512;
    }
    *y = a0 & 0xff;
    if (*y + *h > 256) {
        *y -= 256;
    }
}

static void DrawSprites(int engine, const G2glEngine *e, const ObjList *list, bool objFirst) {
    const uint8_t *oam = e->oam;
    for (int n = list->count - 1; n >= 0; n--) {
        const int i = list->index[n];
        const uint16_t a0 = OamHalf(oam, i * 8), a1 = OamHalf(oam, i * 8 + 2), a2 = OamHalf(oam, i * 8 + 4);
        const Sprite *s = SpriteFor(engine, e, a0, a1, a2);
        if (s == NULL || !s->solid) {
            continue;
        }
        int x, y, bw, bh;
        ObjBox(a0, a1, &x, &y, &bw, &bh);
        const float w = s->w, h = s->h, inv = 1.0f / ATLAS;
        float s0 = s->x * inv, t0 = s->y * inv, s1 = (s->x + w) * inv, t1 = (s->y + h) * inv;
        float xy[8];
        if (!(a0 & 0x100)) {
            if (a1 & 0x1000) {
                const float tmp = s0;
                s0 = s1;
                s1 = tmp;
            }
            if (a1 & 0x2000) {
                const float tmp = t0;
                t0 = t1;
                t1 = tmp;
            }
            Sides(x, y, w, h, inv, xy, &s0, &t0, &s1, &t1);
        } else {
            // Texture = A (screen - centre) + texture centre, A in 8.8: the sprite's corners go to the screen by A's
            // inverse
            const int group = (a1 >> 9) & 31;
            const int16_t pa = (int16_t)OamHalf(oam, group * 32 + 6), pb = (int16_t)OamHalf(oam, group * 32 + 14);
            const int16_t pc = (int16_t)OamHalf(oam, group * 32 + 22), pd = (int16_t)OamHalf(oam, group * 32 + 30);
            const float det = (float)pa * pd - (float)pb * pc;
            if (det == 0.0f) {
                continue;
            }
            const float ia = 256.0f * pd / det, ib = -256.0f * pb / det;
            const float ic = -256.0f * pc / det, id = 256.0f * pa / det;
            const float cx = x + bw * 0.5f, cy = y + bh * 0.5f;
            const float tx[4] = {-w / 2, w / 2, w / 2, -w / 2}, ty[4] = {-h / 2, -h / 2, h / 2, h / 2};
            for (int c = 0; c < 4; c++) {
                xy[c * 2] = sRect.x + (cx + ia * tx[c] + ib * ty[c]) * sKx;
                xy[c * 2 + 1] = sRect.y + (cy + ic * tx[c] + id * ty[c]) * sKy;
            }
        }
        const float st[8] = {s0, t0, s1, t0, s1, t1, s0, t1};
        const Mix mix = MixOf(e, ((a0 >> 10) & 3) == 1 || objFirst);
        UseTexture(sAtlasTex[s->page]);
        if (!mix.on) {
            UseBlend(0);
            Quad(xy, st, 255, 255);
            continue;
        }
        if (mix.eva + mix.evb == 16) {
            UseBlend(2);
        } else {
            if (mix.evb < 16) {
                UseBlend(3);
                Quad(xy, st, 255, (uint8_t)((16 - mix.evb) * 255 / 16));
            }
            UseBlend(1);
        }
        if (mix.eva > 0) {
            Quad(xy, st, 255, (uint8_t)(mix.eva * 255 / 16));
        }
    }
    UseBlend(0);
}

// ---- Windows ---------------------------------------------------------------------------------------------------
#define MAX_REGIONS 25
typedef struct Region {
    int x0, y0, x1, y1;
    uint8_t layers; // BG0-3, OBJ, effects
} Region;

// Whether a window's range on an axis holds v; one that ends before it starts goes around
static bool Inside(uint16_t range, int v) {
    const int from = range >> 8, to = range & 255;
    return from <= to ? v >= from && v < to : v >= from || v < to;
}

static int Clamp(int v, int low, int high) { return v < low ? low : v > high ? high : v; }

static void Sort(int *v, int n) {
    for (int i = 1; i < n; i++) {
        for (int j = i; j > 0 && v[j - 1] > v[j]; j--) {
            const int t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
    }
}

// Cuts lines y0 to y1 into rectangles by what the windows let show
static int Regions(const G2glEngine *e, int y0, int y1, Region *out) {
    const uint32_t d = e->dispcnt;
    if (!(d & 0x6000)) {
        out[0] = (Region){0, y0, 256, y1, 0x3f};
        return 1;
    }
    int xs[6] = {0, 256}, ys[6] = {y0, y1}, count = 0;
    for (int w = 0; w < 2; w++) {
        const bool on = (d & (0x2000u << w)) != 0; // one that is off cuts nothing
        xs[2 + w * 2] = on ? e->winh[w] >> 8 : 0;
        xs[3 + w * 2] = on ? e->winh[w] & 255 : 0;
        ys[2 + w * 2] = on ? Clamp(e->winv[w] >> 8, y0, y1) : y0;
        ys[3 + w * 2] = on ? Clamp(e->winv[w] & 255, y0, y1) : y0;
    }
    Sort(xs, 6);
    Sort(ys, 6);
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 5; j++) {
            if (ys[i] == ys[i + 1] || xs[j] == xs[j + 1]) {
                continue;
            }
            uint8_t layers = e->winout & 0x3f;
            for (int w = 1; w >= 0; w--) {
                if ((d & (0x2000u << w)) && Inside(e->winh[w], xs[j]) && Inside(e->winv[w], ys[i])) {
                    layers = (e->winin >> (8 * w)) & 0x3f;
                }
            }
            if (count > 0 && out[count - 1].y0 == ys[i] && out[count - 1].layers == layers) {
                out[count - 1].x1 = xs[j + 1];
            } else {
                out[count++] = (Region){xs[j], ys[i], xs[j + 1], ys[i + 1], layers};
            }
        }
    }
    return count;
}

// ---- A screen --------------------------------------------------------------------------------------------------
int g2gl_init(void) {
#define G2_LOAD(ret, name, args)                                                                                      \
    if ((*(void **)&gl_##name = dos_gl_proc("gl" #name)) == NULL) {                                                   \
        fprintf(stderr, "[gl2d] no gl" #name "\n");                                                                   \
        return 0;                                                                                                     \
    }
    G2_FUNCS(G2_LOAD)
    dos_gl_window_size(&sWindowW, &sWindowH);
    for (int e = 0; e < 2; e++) {
        for (int r = 0; r < R_COUNT; r++) {
            if ((sCopy[e][r] = calloc(1, kRegionSize[e][r])) == NULL) {
                return 0;
            }
        }
    }
    for (int q = 0; q < MAX_QUADS; q++) {
        static const uint16_t kOrder[6] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; k++) {
            sI[q * 6 + k] = (uint16_t)(q * 4 + kOrder[k]);
        }
    }
    gl_GenTextures(ATLASES, sAtlasTex);
    gl_GenTextures(2, sPictureTex);
    for (int p = 0; p < ATLASES + 2; p++) {
        gl_BindTexture(K_TEXTURE_2D, p < ATLASES ? sAtlasTex[p] : sPictureTex[p - ATLASES]);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, K_CLAMP_TO_EDGE);
        gl_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, K_CLAMP_TO_EDGE);
        if (p < ATLASES) {
            gl_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, ATLAS, ATLAS, 0, K_RGBA, K_UNSIGNED_BYTE, NULL);
        }
    }
    const char *always = getenv("DOS_G2_ALWAYS_DECODE");
    sAlwaysDecode = always && *always == '1';
    return 1;
}

void g2gl_set_always_decode(int on) { sAlwaysDecode = on != 0; }

const char *g2gl_unsupported(int engine, const G2glEngine *e) {
    const uint32_t d = e->dispcnt;
    const int display = (d >> 16) & (engine == 0 ? 3 : 1);
    if (display != 1) {
        return display == 3 ? "main memory display" : NULL;
    }
    const uint32_t on = (d >> 8) & 31;
    for (int bg = 0; bg < 4; bg++) {
        if (!(on & (1u << bg)) || (bg == 0 && engine == 0 && (d & 8))) {
            continue;
        }
        if (!IsText(d & 7, bg)) {
            return "affine or extended BG";
        }
        if ((e->bgcnt[bg] & 0x40) && (e->mosaic & 0xff)) {
            return "BG mosaic";
        }
    }
    bool semi = false;
    for (int i = 0; i < 128 && (on & 16); i++) {
        const uint16_t a0 = OamHalf(e->oam, i * 8), a1 = OamHalf(e->oam, i * 8 + 2);
        int x, y, w, h;
        if (Hidden(a0) || (a0 >> 14) == 3) {
            continue;
        }
        ObjBox(a0, a1, &x, &y, &w, &h);
        if (y >= 192 || y + h <= 0 || x + w <= 0) {
            continue;
        }
        const int kind = (a0 >> 10) & 3;
        if (kind == 3) {
            return "bitmap OBJ";
        }
        if (kind == 2 && (d & 0x8000)) {
            return "OBJ window";
        }
        if ((a0 & 0x1000) && (e->mosaic >> 8)) {
            return "OBJ mosaic";
        }
        semi |= kind == 1;
    }
    const int effect = (e->bldcnt >> 6) & 3;
    const uint32_t all = on | 0x20, first = e->bldcnt & all;
    const bool fade = effect >= 2 && first && (e->evy & 31);
    if (fade && first != all) {
        return "fade of some layers";
    }
    if ((d & 0x6000) && (fade || (MixOf(e, true).on && (semi || (effect == 1 && first))))) {
        Region r[MAX_REGIONS];
        const int n = Regions(e, 0, 192, r);
        for (int i = 0; i < n; i++) {
            if (!(r[i].layers & 0x20)) {
                return "window without effects";
            }
        }
    }
    return NULL;
}

void g2gl_draw(int engine, const G2glEngine *e, const G2glRect *rect, int y0, int y1, G2glDraw3d draw3d, void *ctx) {
    const uint32_t d = e->dispcnt;
    const bool is3d = engine == 0 && (d & 8);
    Place(rect);
    SetBox(0, y0, 256, y1);
    Begin2d();
    if (y0 == 0) {
        g_g2gl_stats.frames++;
        sNow++;
    }
    if (((d >> 16) & 3) == 0 || (d & 0x80)) {
        // Screen off or forced blank: white
        gl_ClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        gl_Clear(K_COLOR_BUFFER_BIT);
        if (d & 0x30000) {
            MasterBright(e->masterBright);
        }
        gl_Disable(K_SCISSOR_TEST);
        return;
    }
    sMemory[engine][R_BG] = e->bg;
    sMemory[engine][R_OBJ] = e->obj;
    sMemory[engine][R_BGEXT] = e->bgExt;
    sMemory[engine][R_OBJEXT] = e->objExt;
    LookAtPalette(engine, e->pal);
    const uint32_t back = sLut[engine][0];
    gl_ClearColor((back & 255) / 255.0f, ((back >> 8) & 255) / 255.0f, ((back >> 16) & 255) / 255.0f, 1.0f);
    gl_Clear(K_COLOR_BUFFER_BIT);

    // What is on, and the OBJs by priority in OAM order
    Region region[MAX_REGIONS];
    const int regions = Regions(e, y0, y1, region);
    static Pages pages[4];
    static ObjList lists[4];
    bool layerOn[4] = {false};
    for (int bg = 0; bg < 4; bg++) {
        lists[bg].count = 0;
        if (!(d & (0x100u << bg))) {
            continue;
        }
        if (bg == 0 && is3d) {
            layerOn[0] = draw3d != NULL;
        } else if (IsText(d & 7, bg)) {
            PrepareLayer(engine, e, bg, &pages[bg]);
            layerOn[bg] = pages[bg].count > 0;
        } else {
            g_g2gl_stats.unsupported++;
        }
    }
    for (int i = 0; i < 128 && (d & 0x1000); i++) {
        const uint16_t a0 = OamHalf(e->oam, i * 8), a1 = OamHalf(e->oam, i * 8 + 2), a2 = OamHalf(e->oam, i * 8 + 4);
        int x, y, w, h;
        if (Hidden(a0) || (a0 >> 14) == 3 || ((a0 >> 10) & 3) >= 2) {
            continue;
        }
        ObjBox(a0, a1, &x, &y, &w, &h);
        if (y >= y1 || y + h <= y0 || x + w <= 0) {
            continue;
        }
        ObjList *l = &lists[(a2 >> 10) & 3];
        l->index[l->count++] = (uint8_t)i;
        g_g2gl_stats.sprites++;
    }

    const int effect = (e->bldcnt >> 6) & 3;
    for (int prio = 3; prio >= 0; prio--) {
        for (int layer = 3; layer >= -1; layer--) {
            const int bit = layer < 0 ? 4 : layer; // the OBJs last, over the BGs of their priority
            if (layer < 0 ? lists[prio].count == 0 : !layerOn[layer] || (e->bgcnt[layer] & 3) != prio) {
                continue;
            }
            int showing = 0;
            for (int r = 0; r < regions; r++) {
                showing += (region[r].layers >> bit) & 1;
            }
            const bool first = effect == 1 && (e->bldcnt & (1u << bit)), whole = showing == regions;
            for (int r = 0; r < regions; r++) {
                if (!((region[r].layers >> bit) & 1)) {
                    continue;
                }
                if (whole) {
                    SetBox(0, y0, 256, y1);
                } else {
                    SetBox(region[r].x0, region[r].y0, region[r].x1, region[r].y1);
                }
                if (layer < 0) {
                    DrawSprites(engine, e, &lists[prio], first);
                } else if (layer == 0 && is3d) {
                    Flush();
                    const int shift = e->bgx[0] & 511;
                    draw3d(ctx, rect, sBox, shift >= 256 ? shift - 512 : shift);
                    Begin2d();
                } else {
                    DrawLayer(&pages[layer], MixOf(e, first));
                }
                if (whole) {
                    break;
                }
            }
        }
    }
    SetBox(0, y0, 256, y1);
    if (effect >= 2 && (e->bldcnt & 0x3f)) {
        MasterBright((uint16_t)((effect - 1) << 14 | (e->evy & 31)));
    }
    MasterBright(e->masterBright);
    Flush();
    gl_Disable(K_SCISSOR_TEST);
}

void g2gl_draw_picture(int slot, const uint32_t *pixels, const G2glRect *rect) {
    Place(rect);
    SetBox(0, 0, 256, 192);
    Begin2d();
    // 256 lines, a power of two; the last 64 never show
    static uint32_t padded[256 * 256];
    memcpy(padded, pixels, 256 * 192 * 4);
    gl_BindTexture(K_TEXTURE_2D, sPictureTex[slot]);
    sBound = sPictureTex[slot];
    gl_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, 256, 256, 0, K_RGBA, K_UNSIGNED_BYTE, padded);
    Rect(rect->x, rect->y, rect->x + rect->w, rect->y + rect->h, 0, 0, 1, 0.75f, 255);
    Flush();
    gl_Disable(K_SCISSOR_TEST);
}

void g2gl_draw_bitmap(int slot, const uint16_t *pixels, uint16_t masterBright, const G2glRect *rect) {
    for (int i = 0; i < 256 * 192; i++) {
        sPixels[i] = Rgba(pixels[i]);
    }
    g2gl_draw_picture(slot, sPixels, rect);
    Begin2d();
    MasterBright(masterBright);
    Flush(); // before what the caller draws next by itself (the MiSTer's border)
    gl_Disable(K_SCISSOR_TEST);
}

void g2gl_draw_blank(float gray, const G2glRect *rect) {
    Place(rect);
    SetBox(0, 0, 256, 192);
    Begin2d();
    gl_ClearColor(gray, gray, gray, 1.0f);
    gl_Clear(K_COLOR_BUFFER_BIT);
    gl_Disable(K_SCISSOR_TEST);
}
