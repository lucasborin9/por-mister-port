// dos-mister: the live game's DS 3D layer on the Pinedra GPU.
//
// At the DS's 3D render point (scanline 215) the runtime hands over the frame's finished polygon list (melonDS
// RenderPolygonRAM: screen positions, depth, w, colours, texture coordinates, in draw order) instead of rasterising
// it in software. The textures are resolved right then, while VRAM holds what the frame used: decoded to RGBA and
// cached by their parameters while their bytes hash the same (the same scheme as port/gl3d/gpu3d_gl.c, which the
// MiSTer replay test measured). The presenter draws the list later, between the 2D layers behind the 3D layer and
// those in front of it, into whatever rectangle the screen has in the layout.
//
// Two slots: the 2D frame drawn during the next frame is the one this 3D frame belongs to on the DS, so the slot is
// the index of the 2D buffer that frame is drawn into, and the presenter picks the slot of the buffer it shows.

#include "mister_present.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DS_W 256
#define DS_H 192
#define MAX_POLYGONS 2048
#define MAX_VERTICES (MAX_POLYGONS * 10)
#define MAX_INDICES (MAX_POLYGONS * 8 * 3)

#define DISP3DCNT_TEXTURES 0x0001
#define DISP3DCNT_ALPHA_TEST 0x0004
#define DISP3DCNT_ALPHA_BLEND 0x0008
#define ATTR_MODE(attr) (((attr) >> 4) & 3)
#define ATTR_DEPTH_WRITE_TRANSLUCENT 0x0800
#define ATTR_DEPTH_EQUAL 0x4000
#define ATTR_ALPHA(attr) (((attr) >> 16) & 31)

enum {
    K_TRIANGLES = 0x0004,
    K_QUADS = 0x0007,
    K_DEPTH_BUFFER_BIT = 0x0100,
    K_LESS = 0x0201,
    K_LEQUAL = 0x0203,
    K_GREATER = 0x0204,
    K_ALWAYS = 0x0207,
    K_SRC_ALPHA = 0x0302,
    K_ONE_MINUS_SRC_ALPHA = 0x0303,
    K_DEPTH_TEST = 0x0B71,
    K_ALPHA_TEST = 0x0BC0,
    K_BLEND = 0x0BE2,
    K_SCISSOR_TEST = 0x0C11,
    K_TEXTURE_2D = 0x0DE1,
    K_UNSIGNED_BYTE = 0x1401,
    K_UNSIGNED_SHORT = 0x1403,
    K_FLOAT = 0x1406,
    K_RGBA = 0x1908,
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
    K_VERTEX_ARRAY = 0x8074,
    K_COLOR_ARRAY = 0x8076,
    K_TEXTURE_COORD_ARRAY = 0x8078,
    K_CLAMP_TO_EDGE = 0x812F,
    K_MIRRORED_REPEAT = 0x8370,
    K_UPPER_LEFT = 0x8CA2,
    K_WINDOW_VERTICES_PND = 0x1D105,
};

#define GL3D_FUNCS(X)                                                                                                 \
    X(void, Clear, (unsigned))                                                                                        \
    X(void, ClearDepth, (double))                                                                                     \
    X(void, Scissor, (int, int, int, int))                                                                            \
    X(void, Enable, (unsigned))                                                                                       \
    X(void, Disable, (unsigned))                                                                                      \
    X(void, DepthFunc, (unsigned))                                                                                    \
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
    X(void, DisableClientState, (unsigned))                                                                           \
    X(void, VertexPointer, (int, unsigned, int, const void *))                                                        \
    X(void, ColorPointer, (int, unsigned, int, const void *))                                                         \
    X(void, TexCoordPointer, (int, unsigned, int, const void *))                                                      \
    X(void, DrawElements, (unsigned, int, unsigned, const void *))                                                    \
    X(const unsigned char *, GetString, (unsigned))                                                                   \
    X(void, Begin, (unsigned))                                                                                        \
    X(void, End, (void))                                                                                              \
    X(void, Color4f, (float, float, float, float))                                                                    \
    X(void, Vertex2f, (float, float))

#define GL3D_DECLARE(ret, name, args) static ret(*g_##name) args;
GL3D_FUNCS(GL3D_DECLARE)
static void (*g_WindowOriginPND)(unsigned);

static int sReady; // 0 not tried, 1 ready, -1 off
static bool sWindowVertices;

static bool Load(void) {
#define GL3D_LOAD(ret, name, args)                                                                                    \
    if ((*(void **)&g_##name = dos_mister_gl_proc("gl" #name)) == NULL) {                                             \
        fprintf(stderr, "[mister3d] no gl" #name "\n");                                                               \
        return false;                                                                                                 \
    }
    GL3D_FUNCS(GL3D_LOAD)
    *(void **)&g_WindowOriginPND = dos_mister_gl_proc("glWindowOriginPND");
    const char *ext = (const char *)g_GetString(K_EXTENSIONS);
    sWindowVertices = ext && strstr(ext, "GL_PND_window_vertices") && g_WindowOriginPND;
    if (!sWindowVertices) {
        fprintf(stderr, "[mister3d] the driver has no window vertices: 3D stays in software\n");
        return false;
    }
    fprintf(stderr, "[mister3d] 3D on the GPU\n");
    return true;
}

bool dos_mister_3d_active(void) {
    if (sReady == 0) {
        const char *off = getenv("DOS_MISTER_3D");
        if (!dos_mister_present_active() || (off && *off == '0')) {
            sReady = -1;
        } else {
            sReady = Load() ? 1 : -1;
        }
    }
    return sReady == 1;
}

// ---- Texture memory of the frame being captured (melonDS's flat views: 512 KiB texels, 128 KiB palettes) --------
static const uint8_t *sTexMem, *sPalMem;
static inline uint8_t TexByte(uint32_t a) { return sTexMem[a & 0x7ffff]; }
static inline uint16_t TexHalf(uint32_t a) { return (uint16_t)(TexByte(a) | TexByte(a + 1) << 8); }
static inline uint16_t PalColor(uint32_t a) {
    return (uint16_t)(sPalMem[a & 0x1ffff] | sPalMem[(a + 1) & 0x1ffff] << 8);
}

typedef struct TexInfo {
    int format, width, height;
    uint32_t base, palette;
    bool color0Transparent;
} TexInfo;

static TexInfo InfoOf(uint32_t param, uint32_t paletteBase) {
    int format = (param >> 26) & 7;
    TexInfo t = {
        .format = format,
        .width = 8 << ((param >> 20) & 7),
        .height = 8 << ((param >> 23) & 7),
        .base = (param & 0xffff) * 8,
        .palette = paletteBase * (format == 2 ? 8 : 16),
        .color0Transparent = (param & 0x20000000) != 0,
    };
    return t;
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

static void Decode(const TexInfo *t, uint32_t *out) {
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
            case 2: c = lut[(TexByte(base + texel / 4) >> ((texel % 4) * 2)) & 3]; break;
            case 3: c = lut[(TexByte(base + texel / 2) >> ((texel % 2) * 4)) & 15]; break;
            case 4: c = lut[TexByte(base + texel)]; break;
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
            default: c = 0xffffffffu; break;
            }
            out[texel] = c;
        }
    }
}

static uint32_t HashRange(const uint8_t *mem, uint32_t mask, uint32_t address, uint32_t length, uint32_t h) {
    for (uint32_t i = 0; i < length; i++) {
        h = (h ^ mem[(address + i) & mask]) * 16777619u;
    }
    return h;
}

static uint32_t HashFast(const uint8_t *mem, uint32_t mask, uint32_t address, uint32_t length, uint32_t h) {
    // Word steps where the range does not wrap (it rarely does)
    if ((address & 3) == 0 && (length & 3) == 0 && (address & mask) + length <= mask + 1) {
        const uint8_t *p = mem + (address & mask);
        for (uint32_t i = 0; i < length; i += 4) {
            uint32_t v;
            memcpy(&v, p + i, 4);
            h = (h ^ v) * 16777619u;
        }
        return h;
    }
    return HashRange(mem, mask, address, length, h);
}

static uint32_t HashTexture(const TexInfo *t) {
    static const int kBits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    uint32_t texels = (uint32_t)(t->width * t->height);
    uint32_t h = HashFast(sTexMem, 0x7ffff, t->base, texels * kBits[t->format] / 8, 2166136261u);
    switch (t->format) {
    case 1: h = HashFast(sPalMem, 0x1ffff, t->palette, 64, h); break;
    case 2: h = HashFast(sPalMem, 0x1ffff, t->palette, 8, h); break;
    case 3: h = HashFast(sPalMem, 0x1ffff, t->palette, 32, h); break;
    case 4: h = HashFast(sPalMem, 0x1ffff, t->palette, 512, h); break;
    case 6: h = HashFast(sPalMem, 0x1ffff, t->palette, 16, h); break;
    case 5: {
        uint32_t infoAddress = 0x20000 + (t->base & 0x1ffff) / 2 + ((t->base >> 17) == 2 ? 0x10000 : 0);
        uint32_t blocks = texels / 16, top = 0;
        h = HashFast(sTexMem, 0x7ffff, infoAddress, blocks * 2, h);
        for (uint32_t i = 0; i < blocks; i++) {
            uint32_t idx = TexHalf(infoAddress + i * 2) & 0x3fff;
            top = idx > top ? idx : top;
        }
        h = HashRange(sPalMem, 0x1ffff, t->palette, top * 4 + 8, h);
        break;
    }
    default: break;
    }
    return h;
}

#define CACHE_SIZE 4096
typedef struct CacheEntry {
    uint64_t key; // 0: empty
    uint32_t hash, checkedFrame;
    unsigned name;
} CacheEntry;
static CacheEntry sCache[CACHE_SIZE];
static int sCacheUsed;
static uint32_t sFrame;
static uint32_t sDecoded[1024 * 1024];
static unsigned long long sUploads;

static void FlushCache(void) {
    for (int i = 0; i < CACHE_SIZE; i++) {
        if (sCache[i].key != 0) {
            g_DeleteTextures(1, &sCache[i].name);
        }
    }
    memset(sCache, 0, sizeof sCache);
    sCacheUsed = 0;
}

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
    uint32_t hash = HashTexture(&t);
    if (e->key == key && e->hash == hash) {
        e->checkedFrame = sFrame;
        return e->name;
    }
    if (e->key == 0) {
        if (sCacheUsed >= CACHE_SIZE * 3 / 4) {
            FlushCache();
            return TextureFor(param, paletteBase);
        }
        e->key = key;
        g_GenTextures(1, &e->name);
        sCacheUsed++;
    }
    e->hash = hash;
    e->checkedFrame = sFrame;
    Decode(&t, sDecoded);
    g_BindTexture(K_TEXTURE_2D, e->name);
    g_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
    g_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
    g_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, Wrap(param & 0x10000, param & 0x40000));
    g_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, Wrap(param & 0x20000, param & 0x80000));
    g_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, t.width, t.height, 0, K_RGBA, K_UNSIGNED_BYTE, sDecoded);
    sUploads++;
    return e->name;
}

// ---- Captured frames ------------------------------------------------------------------------------------------
typedef struct GlVertex {
    float x, y, z, w;
    float s, t;
    uint8_t r, g, b, a;
} GlVertex;

typedef struct DrawState {
    unsigned texture; // 0: untextured
    int env;
    bool blend, depthWrite, depthEqual;
} DrawState;

typedef struct Batch {
    DrawState state;
    int firstIndex, indexCount;
} Batch;

typedef struct Frame {
    bool valid;
    uint32_t dispcnt;
    uint8_t alphaRef;
    uint32_t clear1, clear2;
    int vertexCount, indexCount, batchCount;
    GlVertex vertices[MAX_VERTICES];
    uint16_t indices[MAX_INDICES];
    Batch batches[MAX_POLYGONS];
} Frame;

static Frame sFrames[2];
static Frame *sCur;
static uint16_t sToon[32];

void dos_mister_3d_begin(int slot, uint32_t dispcnt, uint8_t alphaRef, uint32_t clear1, uint32_t clear2,
                         const uint16_t *toon, const uint8_t *texMem, const uint8_t *palMem) {
    sCur = &sFrames[slot & 1];
    sCur->valid = false;
    sCur->dispcnt = dispcnt;
    sCur->alphaRef = alphaRef;
    sCur->clear1 = clear1;
    sCur->clear2 = clear2;
    sCur->vertexCount = sCur->indexCount = sCur->batchCount = 0;
    memcpy(sToon, toon, sizeof sToon);
    sTexMem = texMem;
    sPalMem = palMem;
    sFrame++;
}

void dos_mister_3d_polygon(const DosMister3dPolygon *p) {
    Frame *f = sCur;
    if (f == NULL) {
        return;
    }
    uint32_t attr = p->attr;
    int mode = ATTR_MODE(attr);
    int n = p->count;
    if (mode == 3 || n < 3 || f->vertexCount + n > MAX_VERTICES || f->batchCount >= MAX_POLYGONS) {
        return; // shadow volumes are left out
    }
    int format = (p->texParam >> 26) & 7;
    bool textured = (f->dispcnt & DISP3DCNT_TEXTURES) && format != 0;
    DrawState s = {
        .texture = textured ? TextureFor(p->texParam, p->palette) : 0,
        .env = mode == 1 ? K_DECAL : K_MODULATE,
        .blend = p->translucent && (f->dispcnt & DISP3DCNT_ALPHA_BLEND),
        .depthWrite = !p->translucent || (attr & ATTR_DEPTH_WRITE_TRANSLUCENT),
        .depthEqual = (attr & ATTR_DEPTH_EQUAL) != 0,
    };
    Batch *b = f->batchCount > 0 ? &f->batches[f->batchCount - 1] : NULL;
    if (b == NULL || memcmp(&b->state, &s, sizeof s) != 0) {
        b = &f->batches[f->batchCount++];
        b->state = s;
        b->firstIndex = f->indexCount;
        b->indexCount = 0;
    }
    TexInfo t = InfoOf(p->texParam, p->palette);
    float invW = 1.0f / (float)t.width, invH = 1.0f / (float)t.height;
    int alpha5 = ATTR_ALPHA(attr) == 0 ? 31 : ATTR_ALPHA(attr);
    uint8_t a8 = (uint8_t)((alpha5 * 255 + 15) / 31);
    int first = f->vertexCount;
    for (int k = 0; k < n; k++) {
        const DosMister3dVertex *v = &p->v[k];
        GlVertex *o = &f->vertices[f->vertexCount++];
        float w = v->w > 1e-6f ? v->w : 1e-6f;
        o->x = v->x;
        o->y = v->y;
        o->z = v->z;
        o->w = 1.0f / w;
        o->s = v->s * invW;
        o->t = v->t * invH;
        int r = v->r, g = v->g, bl = v->b;
        if (mode == 2) {
            uint16_t toon = sToon[r & 31];
            r = toon & 31;
            g = (toon >> 5) & 31;
            bl = (toon >> 10) & 31;
        }
        o->r = (uint8_t)((r * 255 + 15) / 31);
        o->g = (uint8_t)((g * 255 + 15) / 31);
        o->b = (uint8_t)((bl * 255 + 15) / 31);
        o->a = a8;
    }
    for (int k = 1; k + 1 < n; k++) {
        f->indices[f->indexCount++] = (uint16_t)first;
        f->indices[f->indexCount++] = (uint16_t)(first + k);
        f->indices[f->indexCount++] = (uint16_t)(first + k + 1);
    }
    b->indexCount = f->indexCount - b->firstIndex;
}

// DOS_3D_DUMP=N: the ranges of the Nth captured frame's vertices in the log, to check their scales
static void DumpFrame(const Frame *f) {
    static int frame;
    static int at = -2;
    if (at == -2) {
        const char *v = getenv("DOS_3D_DUMP");
        at = v && *v ? atoi(v) : -1;
    }
    if (at < 0 || ++frame != at || f->vertexCount == 0) {
        return;
    }
    float lo[6], hi[6];
    for (int i = 0; i < f->vertexCount; i++) {
        const GlVertex *v = &f->vertices[i];
        const float c[6] = {v->x, v->y, v->z, v->w, v->s, v->t};
        for (int k = 0; k < 6; k++) {
            lo[k] = i == 0 || c[k] < lo[k] ? c[k] : lo[k];
            hi[k] = i == 0 || c[k] > hi[k] ? c[k] : hi[k];
        }
    }
    fprintf(stderr,
            "[mister3d] frame %d: %d vertices, %d batches; x %.1f..%.1f y %.1f..%.1f z %.4f..%.4f 1/w %.3g..%.3g "
            "s %.3f..%.3f t %.3f..%.3f, dispcnt 0x%x clear 0x%x\n",
            frame, f->vertexCount, f->batchCount, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], lo[3], hi[3], lo[4], hi[4],
            lo[5], hi[5], f->dispcnt, f->clear1);
}

void dos_mister_3d_end(void) {
    if (sCur != NULL) {
        sCur->valid = true;
        DumpFrame(sCur);
    }
    sCur = NULL;
}

// ---- Drawing a captured frame into a rectangle of the window ----------------------------------------------------
static GlVertex sDraw[MAX_VERTICES];
static unsigned long long sDrawn, sBatches;

void dos_mister_3d_draw(int slot, float rx, float ry, float rw, float rh, int windowH, float darken) {
    Frame *f = &sFrames[slot & 1];
    if (sReady != 1 || !f->valid) {
        return;
    }
    const float sx = rw / DS_W, sy = rh / DS_H;
    for (int i = 0; i < f->vertexCount; i++) {
        sDraw[i] = f->vertices[i];
        sDraw[i].x = rx + f->vertices[i].x * sx;
        sDraw[i].y = ry + f->vertices[i].y * sy;
        if (darken > 0.0f) {
            const float k = 1.0f - darken;
            sDraw[i].r = (uint8_t)(sDraw[i].r * k);
            sDraw[i].g = (uint8_t)(sDraw[i].g * k);
            sDraw[i].b = (uint8_t)(sDraw[i].b * k);
        }
    }
    // Only the screen's rectangle: its depth cleared to the DS's clear depth
    int x0 = (int)floorf(rx), y0 = (int)floorf(ry), x1 = (int)ceilf(rx + rw), y1 = (int)ceilf(ry + rh);
    g_Enable(K_SCISSOR_TEST);
    g_Scissor(x0, windowH - y1, x1 - x0, y1 - y0);
    g_DepthMask(1);
    g_ClearDepth((double)((f->clear2 & 0x7fff) * 0x200 + 0x1ff) / 16777216.0);
    g_Clear(K_DEPTH_BUFFER_BIT);

    g_BlendFunc(K_SRC_ALPHA, K_ONE_MINUS_SRC_ALPHA);
    // The rear plane: its colour shows wherever no polygon is, if its alpha says so
    int clearAlpha = (f->clear1 >> 16) & 31;
    if (clearAlpha > 0) {
        uint32_t c = f->clear1;
        g_Disable(K_DEPTH_TEST);
        g_Disable(K_TEXTURE_2D);
        g_Disable(K_ALPHA_TEST);
        (clearAlpha < 31 ? g_Enable : g_Disable)(K_BLEND);
        g_Color4f((c & 31) / 31.0f, ((c >> 5) & 31) / 31.0f, ((c >> 10) & 31) / 31.0f, clearAlpha / 31.0f);
        g_Begin(K_QUADS);
        g_Vertex2f(rx, ry);
        g_Vertex2f(rx + rw, ry);
        g_Vertex2f(rx + rw, ry + rh);
        g_Vertex2f(rx, ry + rh);
        g_End();
        g_Color4f(1, 1, 1, 1);
    }

    g_Enable(K_DEPTH_TEST);
    g_Enable(K_ALPHA_TEST);
    g_AlphaFunc(K_GREATER, (f->dispcnt & DISP3DCNT_ALPHA_TEST) ? (f->alphaRef & 31) / 31.0f : 0.0f);
    g_Enable(K_WINDOW_VERTICES_PND);
    g_WindowOriginPND(K_UPPER_LEFT);
    g_EnableClientState(K_VERTEX_ARRAY);
    g_EnableClientState(K_COLOR_ARRAY);
    g_EnableClientState(K_TEXTURE_COORD_ARRAY);
    g_VertexPointer(4, K_FLOAT, sizeof(GlVertex), &sDraw[0].x);
    g_TexCoordPointer(2, K_FLOAT, sizeof(GlVertex), &sDraw[0].s);
    g_ColorPointer(4, K_UNSIGNED_BYTE, sizeof(GlVertex), &sDraw[0].r);
    bool first = true;
    DrawState cur = {0};
    for (int i = 0; i < f->batchCount; i++) {
        const Batch *b = &f->batches[i];
        const DrawState *s = &b->state;
        if (first || s->texture != cur.texture) {
            if (s->texture == 0) {
                g_Disable(K_TEXTURE_2D);
            } else {
                g_Enable(K_TEXTURE_2D);
                g_BindTexture(K_TEXTURE_2D, s->texture);
            }
        }
        if (first || s->env != cur.env) {
            g_TexEnvi(K_TEXTURE_ENV, K_TEXTURE_ENV_MODE, s->env);
        }
        if (first || s->blend != cur.blend) {
            (s->blend ? g_Enable : g_Disable)(K_BLEND);
        }
        if (first || s->depthWrite != cur.depthWrite) {
            g_DepthMask(s->depthWrite);
        }
        if (first || s->depthEqual != cur.depthEqual) {
            g_DepthFunc(s->depthEqual ? K_LEQUAL : K_LESS);
        }
        cur = *s;
        first = false;
        g_DrawElements(K_TRIANGLES, b->indexCount, K_UNSIGNED_SHORT, &f->indices[b->firstIndex]);
    }
    sBatches += (unsigned long long)f->batchCount;
    sDrawn++;
    g_DisableClientState(K_VERTEX_ARRAY);
    g_DisableClientState(K_COLOR_ARRAY);
    g_DisableClientState(K_TEXTURE_COORD_ARRAY);
    g_Disable(K_WINDOW_VERTICES_PND);
    g_Disable(K_DEPTH_TEST);
    g_Disable(K_ALPHA_TEST);
    g_Disable(K_SCISSOR_TEST);
    g_DepthMask(1);
    g_TexEnvi(K_TEXTURE_ENV, K_TEXTURE_ENV_MODE, K_MODULATE);
    g_Enable(K_TEXTURE_2D);
}

void dos_mister_3d_stats(unsigned long long *frames, unsigned long long *batches, unsigned long long *uploads) {
    *frames = sDrawn;
    *batches = sBatches;
    *uploads = sUploads;
}
