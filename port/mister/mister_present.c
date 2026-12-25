// dos-mister: the game's two screens on the MiSTer, through the Pinedra GPU.
//
// The frontend's present_screens hands each frame's two finished DS screens (ARGB8888, 256 x 192) here instead of
// to SDL. They go up as 256 x 256 textures (the driver's short upload path: a power of two, level 0 only, nearest
// filters set first, BGRA bytes as they are) and are drawn as quads in a 640 x 480 window, raw: nearest filtering,
// no effects. MiSTer's own scaler and the analog output do the rest.
//
// With the 3D layer on the GPU (port/mister/mister_3d.c), engine A's screen is drawn in three layers: what lies
// behind the 3D layer, the 3D polygons, what lies in front of it; then the master brightness as a quad.
//
// Environment:
//   DOS_MISTER_PINEDRA=1        turns it on (otherwise the frontend presents as before)
//   DOS_SCREENS=pip|top|bottom|stacked|side   layout (default pip: the game's screen full, the map small)
//   DOS_PIP_SIZE=N              the small screen's width, percent of the big one's (default 25)
//   DOS_PIP_CORNER=tl|tr|bl|br  its corner (default tr)
//   DOS_PIP_MAIN=top|bottom     which screen is the big one (default bottom, where the game plays)
//   DOS_SCALE=int|fill|border   the largest whole scale, every DS pixel the same size (default: 512 x 384 for one
//                               screen, the small one at half size in the window's corner, DOS_PIP_SIZE ignored), or
//                               fill the window (2.5x), or the whole scale with a border (DOS_BORDER)
//   DOS_BORDER=<file or folder> the borders (default the folder "borders"): PNGs of 640 x 480, the window's size, drawn
//                               over the big screen and under the small one, by their alpha: where the game shows
//                               (x 64 to 575, y 48 to 431 for one screen) transparent, and their edges there may round
//                               it. A folder's, up to 8, in the order of their names. The right stick pushed right
//                               shows the next one, left the one before, with none (the whole scale) after the last
//                               and before the first; pushed up or down, fill, or back from it to the whole scale as
//                               it was, its border too. The choice is kept in dos-border.txt under XDG_CONFIG_HOME (a
//                               border's file name, int, or fill and the whole scale's to go back to), over
//                               DOS_SCALE, until the file goes
//   DOS_VSYNC=0|1               swaps wait for the screen (default 1)
//   DOS_MISTER_3D=0             keeps the 3D layer in software
//   DOS_MISTER_AUDIO=0          no sound to /dev/MrAudio
//   DOS_HOTKEYS=0               no screen hotkeys. They sit on buttons the DS doesn't have, so that Select, L and R
//                               stay the game's: L3 the second screen on or off, R3 the screens swapped, L2 or R2 held
//                               the other screen shown in the main one's place for as long as it is held (a peek; not
//                               in the stacked and side layouts, which show both), the right stick pushed right or left
//                               the next border or the one before. With them on, the game is given none of these four
//                               buttons nor the right stick (the host would take L2 for fast forward, R2, R3 and the
//                               right stick for the touch screen)
//   por-mister: L2 held is the touch screen instead of a peek: the bottom screen in the main place, the right stick
//                               moving the host's touch cursor (drawn there) and R2 touching where it is. PoR needs it
//                               to draw a new game's emblem (START skips it, por_boot.c) and in the Sisters mode. R2 alone peeks
// The driver's own overlay (frame rate, CPU and GPU time) is PND_HUD=1 in the start script.

#include "mister_present.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define WINDOW_W 640
#define WINDOW_H 480
#define DS_W 256
#define DS_H 192
#define TEX 256

enum {
    K_QUADS = 0x0007,
    K_BLEND = 0x0BE2,
    K_DEPTH_TEST = 0x0B71,
    K_CULL_FACE = 0x0B44,
    K_ALPHA_TEST = 0x0BC0,
    K_SCISSOR_TEST = 0x0C11,
    K_TEXTURE_2D = 0x0DE1,
    K_SRC_ALPHA = 0x0302,
    K_ONE_MINUS_SRC_ALPHA = 0x0303,
    K_UNSIGNED_BYTE = 0x1401,
    K_MODELVIEW = 0x1700,
    K_PROJECTION = 0x1701,
    K_RGBA = 0x1908,
    K_BGRA = 0x80E1,
    K_MODULATE = 0x2100,
    K_TEXTURE_ENV_MODE = 0x2200,
    K_TEXTURE_ENV = 0x2300,
    K_NEAREST = 0x2600,
    K_TEXTURE_MAG_FILTER = 0x2800,
    K_TEXTURE_MIN_FILTER = 0x2801,
    K_TEXTURE_WRAP_S = 0x2802,
    K_TEXTURE_WRAP_T = 0x2803,
    K_CLAMP_TO_EDGE = 0x812F,
    K_COLOR_BUFFER_BIT = 0x4000,
};
#define BORDER_TEX_W 1024
#define BORDER_TEX_H 512

#define PRESENT_GL(X)                                                                                                 \
    X(void, Viewport, (int, int, int, int))                                                                           \
    X(void, MatrixMode, (unsigned))                                                                                   \
    X(void, LoadIdentity, (void))                                                                                     \
    X(void, Ortho, (double, double, double, double, double, double))                                                  \
    X(void, Clear, (unsigned))                                                                                        \
    X(void, ClearColor, (float, float, float, float))                                                                 \
    X(void, Enable, (unsigned))                                                                                       \
    X(void, Disable, (unsigned))                                                                                      \
    X(void, BlendFunc, (unsigned, unsigned))                                                                          \
    X(void, GenTextures, (int, unsigned *))                                                                           \
    X(void, BindTexture, (unsigned, unsigned))                                                                        \
    X(void, TexParameteri, (unsigned, unsigned, int))                                                                 \
    X(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))                        \
    X(void, TexEnvi, (unsigned, unsigned, int))                                                                       \
    X(void, Begin, (unsigned))                                                                                        \
    X(void, End, (void))                                                                                              \
    X(void, TexCoord2f, (float, float))                                                                               \
    X(void, Vertex2f, (float, float))                                                                                 \
    X(void, Color4f, (float, float, float, float))                                                                    \
    X(void, PushMatrix, (void))                                                                                       \
    X(void, PopMatrix, (void))

#define PRESENT_DECLARE(ret, name, args) static ret(*p_##name) args;
PRESENT_GL(PRESENT_DECLARE)

static void *sLib;
static int (*pnd_open)(int, int);
static void (*pnd_swap)(void);
static void (*pnd_interval)(int);
static double (*pnd_refresh)(double);
static void *(*pnd_proc)(const char *);

static int sState; // 0 not tried, 1 on, -1 off
enum { T_TOP, T_BOTTOM, T_OVER, T_COUNT };
#define MAX_BORDERS 8
static unsigned sBorderTex[MAX_BORDERS];
static char sBorderName[MAX_BORDERS][64];
static int sBorders;     // loaded
static int sBorder = -1; // shown, or -1 none
static bool sFill;       // without a border: filling the window, else the whole scale
static int sLastInt = -1; // the whole scale's border (or -1 none) to go back to from fill
static unsigned sTex[T_COUNT];
static uint32_t sPad[TEX * TEX];
static DosMisterSplit sSplit[2];

typedef struct Rect {
    float x, y, w, h;
} Rect;
typedef enum { L_PIP, L_TOP, L_BOTTOM, L_STACKED, L_SIDE } Layout;
static Layout sLayout = L_PIP;
static int sPipSize = 25;
static int sMain = 1; // the big screen (pip), the one shown (single), the upper or left one (stacked, side)
static bool sShowSecond = true, sHotkeys = true;
static bool sPeek; // R2 held (or L2, without touch): the other screen in the main one's place
static bool sTouchMode; // por-mister: L2 held: the touch screen (bottom) in the main place, with the cursor

// The screen in the main place now: sMain, or the other one while peeking, or the bottom one (1) while touching
static int Main(void) {
    const bool both = sShowSecond && (sLayout == L_STACKED || sLayout == L_SIDE);
    if (sTouchMode && !both) {
        return 1;
    }
    return sMain ^ (sPeek && !both);
}

// The host's touch cursor (host/video.c), which the presenter draws as the host's own window would
bool pc_video_cursor_state(float *x, float *y, bool *touching);
static void DrawCursor(Rect r, bool shown);
// Where the bottom screen went in the last frame the GPU draws (dos_mister_begin), for the cursor over it
static Rect sCursorRect;
static bool sCursorScreenShown;
static char sCorner[3] = "tr";
static int sIntScale;

static double Now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static const char *Env(const char *name, const char *fallback) {
    const char *v = getenv(name);
    return v && *v ? v : fallback;
}

void *dos_mister_gl_proc(const char *name) {
    if (sLib == NULL) {
        return NULL;
    }
    void *p = dlsym(sLib, name);
    return p != NULL ? p : pnd_proc != NULL ? pnd_proc(name) : NULL;
}

DosMisterSplit *dos_mister_split(int buffer) { return &sSplit[buffer & 1]; }

static void InputOpen(void);

// A border into a texture of its own, the window's size in its top left corner
static void LoadBorder(const char *file) {
    if (sBorders == MAX_BORDERS) {
        return;
    }
    SDL_Surface *loaded = SDL_LoadPNG(file);
    SDL_Surface *argb = loaded != NULL ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ARGB8888) : NULL;
    SDL_DestroySurface(loaded);
    if (argb == NULL || argb->w > BORDER_TEX_W || argb->h > BORDER_TEX_H) {
        fprintf(stderr, "[mister] no border from %s: %s\n", file, argb == NULL ? SDL_GetError() : "larger than 1024 x 512");
        SDL_DestroySurface(argb);
        return;
    }
    uint32_t *pixels = calloc((size_t)BORDER_TEX_W * BORDER_TEX_H, 4);
    if (pixels != NULL) {
        for (int y = 0; y < argb->h; y++) {
            memcpy(&pixels[y * BORDER_TEX_W], (const uint8_t *)argb->pixels + (size_t)y * argb->pitch, (size_t)argb->w * 4);
        }
        unsigned tex;
        p_GenTextures(1, &tex);
        p_BindTexture(K_TEXTURE_2D, tex);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, K_CLAMP_TO_EDGE);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, K_CLAMP_TO_EDGE);
        p_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, BORDER_TEX_W, BORDER_TEX_H, 0, K_BGRA, K_UNSIGNED_BYTE, pixels);
        free(pixels);
        const char *slash = strrchr(file, '/');
        sBorderTex[sBorders] = tex;
        snprintf(sBorderName[sBorders], sizeof sBorderName[0], "%s", slash != NULL ? slash + 1 : file);
        fprintf(stderr, "[mister] border %d: %s, %d x %d\n", sBorders + 1, file, argb->w, argb->h);
        sBorders++;
    }
    SDL_DestroySurface(argb);
}

static int CompareNames(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

// A PNG, or a folder's PNGs in the order of their names
static void LoadBorders(const char *path) {
    int count = 0;
    char **names = SDL_GlobDirectory(path, "*.png", SDL_GLOB_CASEINSENSITIVE, &count);
    if (names == NULL) {
        LoadBorder(path);
        return;
    }
    qsort(names, (size_t)count, sizeof names[0], CompareNames);
    for (int i = 0; i < count; i++) {
        char file[512];
        snprintf(file, sizeof file, "%s/%s", path, names[i]);
        LoadBorder(file);
    }
    SDL_free(names);
}

// The border chosen last (L3 held), kept between runs
static void BorderFile(char *out, size_t size) {
    snprintf(out, size, "%s/dos-border.txt", Env("XDG_CONFIG_HOME", "."));
}

// A border (its index), or none (-1) with the window filled or the whole scale
static void ShowStyle(int border, bool fill, bool keep) {
    sBorder = border;
    sFill = fill && border < 0;
    sIntScale = !sFill;
    if (sIntScale) {
        sLastInt = sBorder;
    }
    const char *name = sBorder >= 0 ? sBorderName[sBorder] : sFill ? "fill" : "int";
    if (keep) {
        char file[512];
        BorderFile(file, sizeof file);
        FILE *f = fopen(file, "w");
        if (f != NULL) {
            // fill keeps the whole scale's style it goes back to
            fprintf(f, "%s%s%s\n", name, sFill ? " " : "", sFill ? (sLastInt >= 0 ? sBorderName[sLastInt] : "int") : "");
            fclose(f);
        }
    }
    fprintf(stderr, "[mister] screen style %s%s%s\n", name, sFill ? ", back to " : "",
            sFill ? (sLastInt >= 0 ? sBorderName[sLastInt] : "int") : "");
}

static bool Open(void) {
    sLib = dlopen("libGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (sLib == NULL) {
        fprintf(stderr, "[mister] no libGL.so.1: %s\n", dlerror());
        return false;
    }
    *(void **)&pnd_open = dlsym(sLib, "pnd_gl_open");
    *(void **)&pnd_swap = dlsym(sLib, "pnd_gl_swap");
    *(void **)&pnd_interval = dlsym(sLib, "pnd_gl_swap_interval");
    *(void **)&pnd_refresh = dlsym(sLib, "pnd_gl_set_refresh");
    *(void **)&pnd_proc = dlsym(sLib, "pnd_gl_get_proc");
    if (pnd_open == NULL || pnd_swap == NULL) {
        fprintf(stderr, "[mister] libGL.so.1 is not Pinedra's\n");
        return false;
    }
#define PRESENT_LOAD(ret, name, args)                                                                                 \
    if ((*(void **)&p_##name = dos_mister_gl_proc("gl" #name)) == NULL) {                                             \
        fprintf(stderr, "[mister] no gl" #name "\n");                                                                 \
        return false;                                                                                                 \
    }
    PRESENT_GL(PRESENT_LOAD)
    if (!pnd_open(WINDOW_W, WINDOW_H)) {
        fprintf(stderr, "[mister] pnd_gl_open failed: is the Pinedra core loaded?\n");
        return false;
    }
    if (pnd_interval != NULL) {
        pnd_interval(atoi(Env("DOS_VSYNC", "1")));
    }
    if (pnd_refresh != NULL) {
        pnd_refresh(59.8261); // the DS's own refresh, for the analog output (and HDMI with vsync_adjust)
    }

    const char *layout = Env("DOS_SCREENS", "pip");
    sLayout = !strcmp(layout, "top")       ? L_TOP
              : !strcmp(layout, "bottom")  ? L_BOTTOM
              : !strcmp(layout, "stacked") ? L_STACKED
              : !strcmp(layout, "side")    ? L_SIDE
                                           : L_PIP;
    sPipSize = atoi(Env("DOS_PIP_SIZE", "25"));
    if (sPipSize < 10 || sPipSize > 60) {
        sPipSize = 25;
    }
    // Dawn of Sorrow plays on the DS's bottom screen; the top one shows the map and status
    sMain = strcmp(Env("DOS_PIP_MAIN", "bottom"), "top") != 0;
    if (sLayout == L_TOP || sLayout == L_STACKED || sLayout == L_SIDE) {
        sMain = 0; // the DS's own order: top screen shown, or upper, or left
    } else if (sLayout == L_BOTTOM) {
        sMain = 1;
    }
    if (sLayout == L_TOP || sLayout == L_BOTTOM) {
        sShowSecond = false;
    }
    strncpy(sCorner, Env("DOS_PIP_CORNER", "tr"), 2);
    const char *scale = Env("DOS_SCALE", "int");
    sFill = !strcmp(scale, "fill");
    sIntScale = !sFill;
    sHotkeys = strcmp(Env("DOS_HOTKEYS", "1"), "0") != 0;

    p_GenTextures(T_COUNT, sTex);
    for (int i = 0; i < T_COUNT; i++) {
        p_BindTexture(K_TEXTURE_2D, sTex[i]);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MIN_FILTER, K_NEAREST);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_MAG_FILTER, K_NEAREST);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_S, K_CLAMP_TO_EDGE);
        p_TexParameteri(K_TEXTURE_2D, K_TEXTURE_WRAP_T, K_CLAMP_TO_EDGE);
    }
    LoadBorders(Env("DOS_BORDER", "borders"));
    {
        int chosen = !strcmp(scale, "border") && sBorders > 0 ? 0 : -1;
        bool fill = sFill;
        char file[512], name[64] = "", back[64] = "";
        BorderFile(file, sizeof file);
        FILE *f = fopen(file, "r");
        if (f != NULL) {
            // int, fill and what it goes back to, or one of the borders (none: an older file's, DOS_SCALE's scale);
            // a border no longer there leaves DOS_SCALE's choice
            if (fscanf(f, "%63s %63s", name, back) >= 1) {
                if (!strcmp(name, "int") || !strcmp(name, "fill") || !strcmp(name, "none")) {
                    chosen = -1;
                    fill = !strcmp(name, "fill") || (!strcmp(name, "none") && fill);
                }
                for (int i = 0; i < sBorders; i++) {
                    chosen = !strcmp(name, sBorderName[i]) ? i : chosen;
                    sLastInt = !strcmp(back, sBorderName[i]) ? i : sLastInt;
                }
            }
            fclose(f);
        }
        ShowStyle(chosen, fill, false);
    }
    InputOpen();
    fprintf(stderr, "[mister] Pinedra: %dx%d window, layout %s, pip %d%% %s, main %s, scale %s, hotkeys %s\n",
            WINDOW_W, WINDOW_H, layout, sPipSize, sCorner, sMain ? "bottom" : "top",
            sBorder >= 0 ? "border" : sIntScale ? "int" : "fill", sHotkeys ? "on" : "off");
    return true;
}

bool dos_mister_present_active(void) {
    if (sState == 0) {
        const char *on = getenv("DOS_MISTER_PINEDRA");
        sState = (on && *on == '1' && Open()) ? 1 : -1;
    }
    return sState == 1;
}

// The largest rectangle of aspect aw:ah inside w x h, centred in it (or at a whole scale of the DS's size)
static Rect Fit(float x, float y, float w, float h, float aw, float ah) {
    float s = w / aw < h / ah ? w / aw : h / ah;
    if (sIntScale && s >= 1.0f) {
        s = (float)(int)s;
    }
    Rect r = {x + (w - aw * s) / 2, y + (h - ah * s) / 2, aw * s, ah * s};
    return r;
}

static void UploadPad(unsigned tex) {
    p_BindTexture(K_TEXTURE_2D, tex);
    p_TexImage2D(K_TEXTURE_2D, 0, K_RGBA, TEX, TEX, 0, K_BGRA, K_UNSIGNED_BYTE, sPad);
}

// A screen as the frontend gave it, or engine A's screen with the split lines' under halves in place
static void Upload(int screen, const uint32_t *pixels, int width, const DosMisterSplit *split) {
    int skip = width > DS_W ? (width - DS_W) / 2 : 0;
    int copy = width < DS_W ? width : DS_W;
    for (int y = 0; y < DS_H; y++) {
        if (split != NULL && split->valid[y]) {
            memcpy(&sPad[y * TEX], &split->under[y * DS_W], DS_W * 4);
        } else {
            memcpy(&sPad[y * TEX], pixels + (size_t)y * width + skip, (size_t)copy * 4);
        }
    }
    UploadPad(sTex[screen]);
}

static void UploadOver(const DosMisterSplit *split) {
    for (int y = 0; y < DS_H; y++) {
        if (split->valid[y]) {
            memcpy(&sPad[y * TEX], &split->over[y * DS_W], DS_W * 4);
        } else {
            memset(&sPad[y * TEX], 0, DS_W * 4);
        }
    }
    UploadPad(sTex[T_OVER]);
}

static void Quad(unsigned tex, Rect r) {
    const float tw = (float)DS_W / TEX, th = (float)DS_H / TEX;
    p_BindTexture(K_TEXTURE_2D, tex);
    p_Color4f(1, 1, 1, 1);
    p_Begin(K_QUADS);
    p_TexCoord2f(0, 0);
    p_Vertex2f(r.x, r.y);
    p_TexCoord2f(tw, 0);
    p_Vertex2f(r.x + r.w, r.y);
    p_TexCoord2f(tw, th);
    p_Vertex2f(r.x + r.w, r.y + r.h);
    p_TexCoord2f(0, th);
    p_Vertex2f(r.x, r.y + r.h);
    p_End();
}

// MASTER_BRIGHT over the split lines: towards white or black by factor/16, a run of equal lines at a time
static void Brightness(const DosMisterSplit *split, Rect r) {
    p_Disable(K_TEXTURE_2D);
    p_Enable(K_BLEND);
    p_BlendFunc(K_SRC_ALPHA, K_ONE_MINUS_SRC_ALPHA);
    const float sy = r.h / DS_H;
    for (int y = 0; y < DS_H;) {
        uint16_t mb = split->bright[y];
        bool on = split->valid[y] != 0;
        int end = y + 1;
        while (end < DS_H && (split->valid[end] != 0) == on && split->bright[end] == mb) {
            end++;
        }
        int mode = mb >> 14, factor = mb & 31;
        if (factor > 16) {
            factor = 16;
        }
        if (on && factor > 0 && (mode == 1 || mode == 2)) {
            float c = mode == 1 ? 1.0f : 0.0f;
            p_Color4f(c, c, c, factor / 16.0f);
            p_Begin(K_QUADS);
            p_Vertex2f(r.x, r.y + y * sy);
            p_Vertex2f(r.x + r.w, r.y + y * sy);
            p_Vertex2f(r.x + r.w, r.y + end * sy);
            p_Vertex2f(r.x, r.y + end * sy);
            p_End();
        }
        y = end;
    }
    p_Disable(K_BLEND);
    p_Enable(K_TEXTURE_2D);
}

static void SetupState(void) {
    p_Viewport(0, 0, WINDOW_W, WINDOW_H);
    p_MatrixMode(K_PROJECTION);
    p_LoadIdentity();
    p_Ortho(0, WINDOW_W, WINDOW_H, 0, -1, 1);
    p_MatrixMode(K_MODELVIEW);
    p_LoadIdentity();
    p_Disable(K_DEPTH_TEST);
    p_Disable(K_CULL_FACE);
    p_Disable(K_ALPHA_TEST);
    p_Disable(K_BLEND);
    p_Disable(K_SCISSOR_TEST);
    p_Enable(K_TEXTURE_2D);
    p_TexEnvi(K_TEXTURE_ENV, K_TEXTURE_ENV_MODE, K_MODULATE);
}

// ---- Input: MiSTer's main program holds the pads and hands them to the Pinedra core, which passes them on to the
// ARM in its control block (physical 0x31000000): "PNDR" at 0x10, the core's version at 0x14 (3 and up pass input
// on), the count of events at 0x2000, and a ring of the last 256 at 0x2800, two words each (the payload; the
// event's count in [31:16] and its type in [15:12]). Type 3 is player 1's buttons ([0] right [1] left [2] down
// [3] up, then A B X Y L R Select Start L2 R2 L3 R3 from bit 4), type 4 its sticks (x, y, rx, ry as signed
// bytes). Player 1 becomes an SDL virtual gamepad, "MiSTer gamepad", so the frontend's own controller code reads
// it as it reads any pad (InputOpen hides the pads SDL itself finds: main holds them, they send nothing).
#define PND_CTRL 0x31000000u
#define PND_CTRL_SIZE 0x3000u
#define PAD_VENDOR 0x1209
#define PAD_PRODUCT 0x0D05

static volatile const uint32_t *sCtl;
static uint32_t sNext, sPadButtons;
static int8_t sPadAxes[4];
static SDL_Joystick *sVirtual;

static void InputOpen(void) {
    int fd = open("/dev/mem", O_RDONLY | O_SYNC);
    if (fd < 0) {
        fprintf(stderr, "[mister] no /dev/mem (%s): no controller\n", strerror(errno));
        return;
    }
    void *p = mmap(NULL, PND_CTRL_SIZE, PROT_READ, MAP_SHARED, fd, PND_CTRL);
    close(fd);
    if (p == MAP_FAILED) {
        fprintf(stderr, "[mister] cannot map the core's control block: no controller\n");
        return;
    }
    volatile const uint32_t *c = p;
    if (c[0x10 / 4] != 0x52444E50u || c[0x14 / 4] < 3) {
        fprintf(stderr, "[mister] this Pinedra core passes no input on (version %u): no controller\n",
                c[0x10 / 4] == 0x52444E50u ? c[0x14 / 4] : 0);
        munmap(p, PND_CTRL_SIZE);
        return;
    }
    sCtl = c;
    sNext = sCtl[0x2000 / 4]; // what happens from now on

    // Only this pad for SDL. It would open the real one too and read once what is held on it, and as main keeps that pad
    // to itself its release never comes: a button held while the game started stayed down for the whole run
    char only[24];
    snprintf(only, sizeof only, "0x%04x/0x%04x", PAD_VENDOR, PAD_PRODUCT);
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, only); // before pc_input_init starts the gamepads

    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = PAD_VENDOR;
    desc.product_id = PAD_PRODUCT;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "MiSTer gamepad";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    sVirtual = id ? SDL_OpenJoystick(id) : NULL;
    fprintf(stderr, "[mister] controller: player 1 from the core (version %u) as SDL's \"MiSTer gamepad\"%s%s\n",
            sCtl[0x14 / 4], sVirtual ? "" : ": the virtual pad failed: ", sVirtual ? "" : SDL_GetError());
}

static void InputPoll(void) {
    if (sCtl == NULL) {
        return;
    }
    uint32_t n = sCtl[0x2000 / 4];
    if ((int32_t)(n - sNext) < 0) {
        sNext = 0; // the core was loaded again: its count starts over
    }
    if (n - sNext > 256) {
        sNext = n - 256;
    }
    for (; sNext != n; sNext++) {
        volatile const uint32_t *e = sCtl + 0x2800 / 4 + 2 * (sNext & 255);
        uint32_t payload = e[0], head = e[1];
        if ((head >> 16) != (sNext & 0xFFFF)) {
            break; // not written yet
        }
        uint32_t type = (head >> 12) & 15;
        if (type == 3) {
            sPadButtons = payload;
        } else if (type == 4) {
            for (int k = 0; k < 4; k++) {
                sPadAxes[k] = (int8_t)(payload >> (8 * k));
            }
            // MiSTer sends the right stick only when the pad's mapping in its menu has it: the log says when it
            // first comes, so a report shows whether it ever did
            static bool sRightSeen;
            if (!sRightSeen && (payload >> 16) != 0) {
                sRightSeen = true;
                fprintf(stderr, "[mister] right stick seen\n");
            }
        }
    }
    if (sVirtual == NULL) {
        return;
    }
    static const struct {
        int bit;
        SDL_GamepadButton button;
    } kMap[] = {
        {0, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},     {1, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
        {2, SDL_GAMEPAD_BUTTON_DPAD_DOWN},      {3, SDL_GAMEPAD_BUTTON_DPAD_UP},
        {4, SDL_GAMEPAD_BUTTON_SOUTH},          {5, SDL_GAMEPAD_BUTTON_EAST}, // the frontend: south DS A, east DS B
        {6, SDL_GAMEPAD_BUTTON_WEST},           {7, SDL_GAMEPAD_BUTTON_NORTH},
        {8, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},  {9, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
        {10, SDL_GAMEPAD_BUTTON_BACK},          {11, SDL_GAMEPAD_BUTTON_START},
        {14, SDL_GAMEPAD_BUTTON_LEFT_STICK},    {15, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
    };
    // The screen hotkeys' buttons (L2, R2, L3, R3) aren't the game's while they are on
    const uint32_t buttons = sHotkeys ? sPadButtons & ~0xF000u : sPadButtons;
    for (size_t i = 0; i < sizeof kMap / sizeof kMap[0]; i++) {
        SDL_SetJoystickVirtualButton(sVirtual, kMap[i].button, (buttons >> kMap[i].bit) & 1);
    }
    SDL_SetJoystickVirtualAxis(sVirtual, SDL_GAMEPAD_AXIS_LEFTX, (Sint16)(sPadAxes[0] * 256));
    SDL_SetJoystickVirtualAxis(sVirtual, SDL_GAMEPAD_AXIS_LEFTY, (Sint16)(sPadAxes[1] * 256));
    // Nor the right stick, which picks the border, except in touch mode (L2 held), where it is the host's touch cursor
    // and R2 its touch (the host's binding is the right trigger)
    const bool touchMode = sHotkeys && (sPadButtons & (1u << 12)) != 0;
    const bool stick = !sHotkeys || touchMode;
    SDL_SetJoystickVirtualAxis(sVirtual, SDL_GAMEPAD_AXIS_RIGHTX, stick ? (Sint16)(sPadAxes[2] * 256) : 0);
    SDL_SetJoystickVirtualAxis(sVirtual, SDL_GAMEPAD_AXIS_RIGHTY, stick ? (Sint16)(sPadAxes[3] * 256) : 0);
    SDL_SetJoystickVirtualAxis(sVirtual, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, (buttons & (1u << 12)) ? 32767 : 0);
    const bool touch = (buttons & (1u << 13)) != 0 || (touchMode && (sPadButtons & (1u << 13)) != 0);
    SDL_SetJoystickVirtualAxis(sVirtual, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, touch ? 32767 : 0);
}

// Player 1's buttons as the core passed them (for the log), and the screen hotkeys: on their press L3 the second
// screen on or off, R3 the screens swapped; L2 or R2 held, the other screen in the main one's place; the right stick
// pushed right or left, the next border or the one before, up or down fill or the whole scale (once a push: it goes
// back near the middle for the next)
#define STICK_PUSHED 80
#define STICK_BACK 40
static uint32_t Controls(int *count, char *name, size_t nameSize) {
    static bool prevL, prevR, prevPeek, pushed;
    InputPoll();
    uint32_t buttons = sPadButtons;
    *count = sCtl != NULL;
    snprintf(name, nameSize, "%s", sCtl != NULL ? "MiSTer gamepad" : "none");
    if (sHotkeys) {
        const bool l = (buttons & (1u << 14)) != 0, r = (buttons & (1u << 15)) != 0;
        static bool prevTouch;
        sTouchMode = (buttons & (1u << 12)) != 0;
        sPeek = !sTouchMode && (buttons & (1u << 13)) != 0;
        if (sPeek != prevPeek) {
            fprintf(stderr, "[mister] peek %s\n", sPeek ? "on" : "off");
            prevPeek = sPeek;
        }
        if (sTouchMode != prevTouch) {
            fprintf(stderr, "[mister] touch mode %s\n", sTouchMode ? "on" : "off");
            prevTouch = sTouchMode;
        }
        if (l && !prevL) {
            sShowSecond = !sShowSecond;
            fprintf(stderr, "[mister] second screen %s\n", sShowSecond ? "on" : "off");
        }
        const int x = sPadAxes[2], y = sPadAxes[3];
        const int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
        if (sTouchMode) {
            pushed = true; // the stick is the cursor's: no border change until it comes back to the middle
        } else if (!pushed && (ax >= STICK_PUSHED || ay >= STICK_PUSHED)) {
            pushed = true;
            if (ax >= ay && sBorders > 0) {
                // The whole scale's borders, -1 (none) to sBorders - 1, round; from fill, on from the one it left
                const int from = sFill ? sLastInt : sBorder;
                ShowStyle((from + 1 + (x > 0 ? 1 : sBorders)) % (sBorders + 1) - 1, false, true);
            } else if (ay > ax) {
                // Fill, or back from it to the whole scale as it was
                ShowStyle(sFill ? sLastInt : -1, !sFill, true);
            }
        } else if (pushed && ax < STICK_BACK && ay < STICK_BACK) {
            pushed = false;
        }
        if (r && !prevR) {
            sMain ^= 1;
            fprintf(stderr, "[mister] screens swapped: main %s\n", sMain ? "bottom" : "top");
        }
        prevL = l;
        prevR = r;
    }
    return buttons;
}

// DOS_SPLIT_DUMP=N: the split of the Nth presented frame as split-under.ppm and split-over.ppm (the over half on
// a grey checkerboard where it is transparent), to see what went behind and in front of the 3D layer
static void DumpSplit(const DosMisterSplit *split) {
    static int frame;
    static int at = -2;
    if (at == -2) {
        const char *v = getenv("DOS_SPLIT_DUMP");
        at = v && *v ? atoi(v) : -1;
    }
    if (at < 0 || ++frame != at) {
        return;
    }
    if (split == NULL) {
        fprintf(stderr, "[mister] split dump: frame %d has no split lines\n", frame);
        return;
    }
    for (int half = 0; half < 2; half++) {
        FILE *f = fopen(half ? "split-over.ppm" : "split-under.ppm", "wb");
        if (f == NULL) {
            continue;
        }
        fprintf(f, "P6\n%d %d\n255\n", DS_W, DS_H);
        for (int y = 0; y < DS_H; y++) {
            for (int x = 0; x < DS_W; x++) {
                uint32_t c = half ? split->over[y * DS_W + x] : split->under[y * DS_W + x];
                unsigned a = c >> 24, bg = ((x >> 3) ^ (y >> 3)) & 1 ? 0x60 : 0x90;
                unsigned rgb[3] = {(c >> 16) & 255, (c >> 8) & 255, c & 255};
                for (int k = 0; k < 3; k++) {
                    unsigned v = half ? (rgb[k] * a + bg * (255 - a)) / 255 : rgb[k];
                    fputc((int)v, f);
                }
            }
        }
        fclose(f);
    }
    int lines = 0;
    for (int y = 0; y < DS_H; y++) {
        lines += split->valid[y] != 0;
    }
    fprintf(stderr, "[mister] split dump: frame %d, %d split lines, screen %d, fade3d 0x%x\n", frame, lines,
            split->screen, split->fade3d);
}

// Where the screens go now
static void Place(Rect rect[2], bool shown[2]) {
    const int main = Main(), second = main ^ 1;
    Layout layout = sShowSecond ? sLayout : L_TOP; // L_TOP here: the main screen alone
    if (sShowSecond && (sLayout == L_TOP || sLayout == L_BOTTOM)) {
        layout = L_PIP; // a single-screen layout with the second screen asked for
    }
    switch (layout) {
    case L_TOP:
    case L_BOTTOM:
        rect[main] = Fit(0, 0, WINDOW_W, WINDOW_H, DS_W, DS_H);
        shown[main] = true;
        break;
    case L_STACKED: {
        Rect both = Fit(0, 0, WINDOW_W, WINDOW_H, DS_W, DS_H * 2);
        rect[main] = (Rect){both.x, both.y, both.w, both.h / 2};
        rect[second] = (Rect){both.x, both.y + both.h / 2, both.w, both.h / 2};
        shown[0] = shown[1] = true;
        break;
    }
    case L_SIDE: {
        Rect both = Fit(0, 0, WINDOW_W, WINDOW_H, DS_W * 2, DS_H);
        rect[main] = (Rect){both.x, both.y, both.w / 2, both.h};
        rect[second] = (Rect){both.x + both.w / 2, both.y, both.w / 2, both.h};
        shown[0] = shown[1] = true;
        break;
    }
    case L_PIP:
    default: {
        rect[main] = Fit(0, 0, WINDOW_W, WINDOW_H, DS_W, DS_H);
        float w = rect[main].w * sPipSize / 100.0f, h = w * DS_H / DS_W, m = 8.0f;
        float x = sCorner[1] == 'l' ? rect[main].x + m : rect[main].x + rect[main].w - w - m;
        float y = sCorner[0] == 'b' ? rect[main].y + rect[main].h - h - m : rect[main].y + m;
        if (sIntScale) {
            // Half the DS's size, mostly in the border the big screen leaves, clear of a CRT's overscan. Whole even
            // places: with PND_240P=1 (240 lines on a 15 kHz CRT) the big screen's lines are the CRT's
            w = DS_W / 2;
            h = DS_H / 2;
            x = sCorner[1] == 'l' ? 16 : WINDOW_W - w - 16;
            y = sCorner[0] == 'b' ? WINDOW_H - h - 16 : 16;
        }
        rect[second] = (Rect){x, y, w, h};
        shown[0] = shown[1] = true;
        break;
    }
    }
}

int dos_mister_begin(DosMisterPlace places[2]) {
    int pads = 0;
    char name[64];
    Controls(&pads, name, sizeof name);
    Rect rect[2] = {{0}, {0}};
    bool shown[2] = {false, false};
    Place(rect, shown);
    int count = 0;
    // The big screen first, the small one over it
    for (int i = 0; i < 2; i++) {
        const int s = Main() ^ i;
        if (shown[s]) {
            places[count++] = (DosMisterPlace){s, rect[s].x, rect[s].y, rect[s].w, rect[s].h};
        }
    }
    sCursorRect = rect[1];
    sCursorScreenShown = shown[1];
    return count;
}

// por-mister: the touch cursor over the GPU's frame, with the matrices kept as DrawBorder keeps them
void dos_mister_end(void) {
    float cx, cy;
    bool touching;
    if (sCursorScreenShown && pc_video_cursor_state(&cx, &cy, &touching)) {
        p_MatrixMode(K_PROJECTION);
        p_PushMatrix();
        p_MatrixMode(K_MODELVIEW);
        p_PushMatrix();
        SetupState();
        DrawCursor(sCursorRect, true);
        p_MatrixMode(K_PROJECTION);
        p_PopMatrix();
        p_MatrixMode(K_MODELVIEW);
        p_PopMatrix();
    }
    pnd_swap();
}

// The border, over the big screen and under the small one; the matrices and the state as they were
static void DrawBorder(void) {
    p_MatrixMode(K_PROJECTION);
    p_PushMatrix();
    p_MatrixMode(K_MODELVIEW);
    p_PushMatrix();
    SetupState();
    p_Enable(K_BLEND);
    p_BlendFunc(K_SRC_ALPHA, K_ONE_MINUS_SRC_ALPHA);
    p_BindTexture(K_TEXTURE_2D, sBorderTex[sBorder]);
    p_Color4f(1, 1, 1, 1);
    const float tw = (float)WINDOW_W / BORDER_TEX_W, th = (float)WINDOW_H / BORDER_TEX_H;
    p_Begin(K_QUADS);
    p_TexCoord2f(0, 0);
    p_Vertex2f(0, 0);
    p_TexCoord2f(tw, 0);
    p_Vertex2f(WINDOW_W, 0);
    p_TexCoord2f(tw, th);
    p_Vertex2f(WINDOW_W, WINDOW_H);
    p_TexCoord2f(0, th);
    p_Vertex2f(0, WINDOW_H);
    p_End();
    p_Disable(K_BLEND);
    p_MatrixMode(K_PROJECTION);
    p_PopMatrix();
    p_MatrixMode(K_MODELVIEW);
    p_PopMatrix();
}

void dos_mister_border(void) {
    if (sState == 1 && sBorder >= 0) {
        DrawBorder();
    }
}

// por-mister: the host's touch cursor over the bottom screen where it is shown: a black-edged square, white at rest
// and blue while touching, as the host's window draws it, a little larger than a DS pixel at any scale
static void FillRect(float x, float y, float w, float h, float r, float g, float b) {
    p_Color4f(r, g, b, 1);
    p_Begin(K_QUADS);
    p_Vertex2f(x, y);
    p_Vertex2f(x + w, y);
    p_Vertex2f(x + w, y + h);
    p_Vertex2f(x, y + h);
    p_End();
}

static void DrawCursor(Rect r, bool shown) {
    float cx, cy;
    bool touching;
    if (!shown || !pc_video_cursor_state(&cx, &cy, &touching)) {
        return;
    }
    const float x = r.x + (SDL_floorf(cx) + 0.5f) * r.w / DS_W, y = r.y + (SDL_floorf(cy) + 0.5f) * r.h / DS_H;
    const float s = SDL_max(3.0f, r.w / DS_W * 1.5f);
    p_Disable(K_TEXTURE_2D);
    FillRect(x - s - 1, y - s - 1, 2 * s + 2, 2 * s + 2, 0, 0, 0);
    FillRect(x - s, y - s, 2 * s, 2 * s, touching ? 0.12f : 1, touching ? 0.55f : 1, 1);
    SetupState();
}

bool dos_mister_present(const uint32_t *top, int top_width, const uint32_t *bottom, int bottom_width) {
    static double since, spent;
    static int frames;
    static uint32_t buttonsSeen;
    static char padName[64];
    if (sState != 1) {
        return false;
    }
    double t0 = Now();
    int padCount = 0;
    buttonsSeen |= Controls(&padCount, padName, sizeof padName);

    const uint32_t *src[2] = {top, bottom};
    const int widths[2] = {top_width, bottom_width};
    Rect rect[2] = {{0}, {0}};
    bool shown[2] = {false, false};
    Place(rect, shown);
    const int main = Main(), second = main ^ 1;

    // Engine A's screen, split around the 3D layer, when the 3D layer is on the GPU
    unsigned front = dos_gpu2d_front_index() & 1;
    const DosMisterSplit *split = NULL;
    if (dos_mister_3d_active()) {
        const DosMisterSplit *s = &sSplit[front];
        for (int y = 0; y < DS_H; y++) {
            if (s->valid[y]) {
                split = s;
                break;
            }
        }
    }
    int splitScreen = split != NULL ? split->screen & 1 : -1;
    DumpSplit(split);
    for (int s = 0; s < 2; s++) {
        if (shown[s] && src[s] != NULL) {
            Upload(s, src[s], widths[s], s == splitScreen ? split : NULL);
        }
    }
    if (split != NULL && shown[splitScreen]) {
        UploadOver(split);
    }

    SetupState();
    p_ClearColor(0, 0, 0, 1);
    p_Clear(K_COLOR_BUFFER_BIT);
    // The big screen first, the small one over it
    const int order[2] = {main, second};
    for (int i = 0; i < 2; i++) {
        int s = order[i];
        if (!shown[s] || src[s] == NULL) {
            continue;
        }
        Quad(sTex[s], rect[s]);
        if (s == splitScreen) {
            int evy = split->fade3d & 31;
            float darken = (split->fade3d >> 8) == 3 ? (evy > 16 ? 16 : evy) / 16.0f : 0.0f;
            dos_mister_3d_draw((int)front, rect[s].x, rect[s].y, rect[s].w, rect[s].h, WINDOW_H, darken);
            SetupState();
            p_Enable(K_BLEND);
            p_BlendFunc(K_SRC_ALPHA, K_ONE_MINUS_SRC_ALPHA);
            Quad(sTex[T_OVER], rect[s]);
            p_Disable(K_BLEND);
            Brightness(split, rect[s]);
        }
        if (i == 0 && sBorder >= 0) {
            DrawBorder();
            SetupState();
        }
    }
    DrawCursor(rect[1], shown[1] && src[1] != NULL);
    pnd_swap();
    dos_io_save_tick();

    double t1 = Now();
    spent += t1 - t0;
    frames++;
    if (since == 0) {
        since = t1;
    } else if (t1 - since >= 1.0) {
        unsigned long long f3 = 0, b3 = 0, u3 = 0;
        dos_mister_3d_stats(&f3, &b3, &u3);
        fprintf(stderr,
                "[mister] %.1f fps, present %.2f ms/frame, 3d frames %llu batches %llu uploads %llu, pads %d (%s), "
                "buttons 0x%05x\n",
                frames / (t1 - since), spent * 1e3 / frames, f3, b3, u3, padCount, padName[0] ? padName : "none",
                buttonsSeen);
        since = t1;
        spent = 0;
        frames = 0;
        buttonsSeen = 0;
    }
    return true;
}

// ---- Sound: the DS mix (32728.5 Hz stereo) resampled to 48 kHz for /dev/MrAudio ------------------------------
#define DS_RATE (33513982.0 / 1024.0)
#define OUT_RATE 48000.0

static int sAudioState; // 0 not tried, 1 on, -1 off
static int sAudioFd = -1;
static double sPhase; // the next output frame's position, in input frames from the current block's first
static int16_t sLast[2];
static unsigned long long sAudioFrames, sAudioDropped;
static unsigned long long sAudioGaps;
// /dev/MrAudio doesn't tell how much it still has to play, so that is counted here: the frames written less those
// played since the last start from empty
#define QUEUE_WANTED (OUT_RATE * 0.060)
static double sQueueStart;      // when the device started from empty, in seconds; 0 before the first sound
static double sQueueWritten;    // frames written since
static double sRate = 1.0;      // how much faster than the DS's rate the sound is played

void dos_mister_audio_stats(unsigned long long *gaps, unsigned long long *dropped) {
    *gaps = sAudioGaps;
    *dropped = sAudioDropped;
}

bool dos_mister_audio_active(void) {
    if (sAudioState == 0) {
        sAudioState = -1;
        if (dos_mister_present_active() && strcmp(Env("DOS_MISTER_AUDIO", "1"), "0") != 0) {
            sAudioFd = open("/dev/MrAudio", O_WRONLY | O_NONBLOCK);
            if (sAudioFd >= 0) {
                sAudioState = 1;
                fprintf(stderr, "[mister] sound to /dev/MrAudio\n");
            } else {
                fprintf(stderr, "[mister] no /dev/MrAudio (%s): no sound\n", strerror(errno));
            }
        }
    }
    return sAudioState == 1;
}

void dos_mister_audio_write(const int16_t *in, uint32_t count) {
    static int16_t out[4096 * 2];
    if (sAudioState != 1 || count == 0) {
        return;
    }
    // The output runs dry at the start and when a frame came late. It is then filled up with silence first, so that
    // the next late frame has room; around that the sound is played up to 0.5% faster or slower to keep it there
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const double t = (double)now.tv_sec + (double)now.tv_nsec / 1e9;
    double queued = sQueueWritten - (t - sQueueStart) * OUT_RATE;
    if (sQueueStart == 0 || queued <= 0) {
        static const int16_t kSilence[(int)QUEUE_WANTED * 2];
        sAudioGaps += sQueueStart != 0;
        ssize_t w = write(sAudioFd, kSilence, sizeof(kSilence));
        sQueueStart = t;
        sQueueWritten = queued = w > 0 ? (double)(w / 4) : 0;
    }
    double wanted = queued / QUEUE_WANTED;
    wanted = wanted < 0.995 ? 0.995 : wanted > 1.005 ? 1.005 : wanted;
    sRate += (wanted - sRate) * 0.05;
    const double step = DS_RATE / OUT_RATE * sRate;
    uint32_t n = 0;
    // Linear between neighbours; position -1 is the last frame of the block before
    while (n < 4096) {
        int i = sPhase < 0 ? -1 : (int)sPhase;
        if (i + 1 >= (int)count) {
            break;
        }
        double frac = sPhase - i;
        for (int c = 0; c < 2; c++) {
            int a = i < 0 ? sLast[c] : in[i * 2 + c];
            int b = in[(i + 1) * 2 + c];
            out[n * 2 + c] = (int16_t)(a + (b - a) * frac);
        }
        n++;
        sPhase += step;
    }
    sPhase -= (double)count;
    if (sPhase < -1.0) {
        sPhase = -1.0;
    }
    sLast[0] = in[(count - 1) * 2];
    sLast[1] = in[(count - 1) * 2 + 1];
    if (queued > QUEUE_WANTED * 4) {
        // The game ran faster than the sound plays: dropped, as the delay would only grow
        sAudioDropped += n;
    } else if (n > 0) {
        // Never blocks: when the device is full (the game running faster than the sound plays), the rest is dropped
        ssize_t w = write(sAudioFd, out, n * 4);
        uint32_t written = w > 0 ? (uint32_t)w / 4 : 0;
        sAudioFrames += written;
        sQueueWritten += written;
        sAudioDropped += n - written;
    }
}
