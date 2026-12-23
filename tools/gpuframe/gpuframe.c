// dos-mister: checks the GPU's frames (port/nsp_mister/gpu_frame.c) on a PC against the host's software ones.
//
// The game runs headless under qemu with DOS_FRAME_DUMP=<file>, which records whole frames: registers, VRAM, palettes,
// OAM, polygons and the software picture (port/nsp_mister/frame_state.c). Each one is put back in the DS's memory
// here, drawn through the same code as on the MiSTer with the PC's OpenGL, read back and compared.
//
//   gpuframe <file.dosf> [picture folder]
// Environment:
//   DOS_LAYOUT=1x|big|pip|int   the screens side by side at the DS's size (default), one at 2.5 times, or the MiSTer's
//                           big screen with the small one over it, at 2.5x or 2x (only compared well at 1x and big)
//   DOS_WINDOW=<frame>      writes the whole window at that frame as <folder>/window.ppm
//   DOS_WORST=<n>           writes the n worst frames as <folder>/<frame>-<screen>.ppm: ours, software, difference
// The recordings and pictures hold game data from the user's ROM: they stay out of the repository.
#include "frame_state.h"
#include "gpu3d.h"
#include "gpu3d_internal.h"
#include "gpu_frame.h"
#include "memmap.h"
#include "vram.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void *dos_gl_proc(const char *name);
void dos_gl_swap(void);
extern unsigned long long g_dos_gl_stats[4], g_dos_gl_stencil_frames;

// frame_state.c draws through the MiSTer's presenter; here main does it
void dos_nsp_mister_draw(const uint32_t *software) { (void)software; }

static void (*gl_ReadPixels)(int, int, int, int, unsigned, unsigned, void *);
static void (*gl_PixelStorei)(unsigned, int);

#define WIN_W 640
#define WIN_H 480
static uint8_t sRead[WIN_W * WIN_H * 4];
static uint32_t sOurs[2][256 * 192], sTheirs[256 * 384];
static Gpu3dPolygonList sList;

static bool Get(FILE *f, void *to, size_t size) { return fread(to, 1, size, f) == size; }

static bool Load(FILE *f) {
    DosFrameHeader h;
    if (!Get(f, &h, sizeof h) || h.magic != DOS_FRAME_MAGIC) {
        return false;
    }
    DosFrame *d = &g_dos_frame;
    d->number = h.number;
    d->powcnt = h.powcnt;
    d->bands = (int)h.bands;
    if (!Get(f, d->band, sizeof d->band[0] * h.bands)) {
        return false;
    }
    for (int i = 0; i < 10; i++) {
        if (i != 7) {
            *(volatile uint8_t *)(uintptr_t)(0x04000240 + i) = h.vramcnt[i];
        }
    }
    pc_vram_sync();
    *(volatile uint16_t *)(uintptr_t)0x04000060 = h.disp3dcnt;
    memcpy((void *)(uintptr_t)0x04000330, h.regs3d, sizeof h.regs3d);
    for (int e = 0; e < 2; e++) {
        memcpy((void *)(uintptr_t)(0x04000000 + 0x1000 * e), d->band[0].regs[e], DOS_FRAME_REGS);
        *(volatile uint16_t *)(uintptr_t)(0x0400006c + 0x1000 * e) = d->band[0].bright[e];
    }
    sList.count = (int)h.polygons;
    sList.manualSort = h.manualSort;
    sList.wBuffer = h.wBuffer;
    pc_gpu3d_rendered = &sList;
    return Get(f, pc_vram_bank(PC_VRAM_A), DOS_FRAME_VRAM) && Get(f, (void *)(uintptr_t)0x05000000, 0x800) &&
           Get(f, (void *)(uintptr_t)0x07000000, 0x800) &&
           Get(f, sList.polygons, sizeof sList.polygons[0] * h.polygons) && Get(f, sTheirs, sizeof sTheirs);
}

static void ReadScreen(const DosPlace *p) {
    // The window pixel at the middle of each DS pixel
    for (int y = 0; y < 192; y++) {
        const int wy = (int)(p->rect.y + ((float)y + 0.5f) * p->rect.h / 192);
        for (int x = 0; x < 256; x++) {
            const int wx = (int)(p->rect.x + ((float)x + 0.5f) * p->rect.w / 256);
            const uint8_t *c = sRead + ((WIN_H - 1 - wy) * WIN_W + wx) * 4;
            sOurs[p->screen][y * 256 + x] = c[0] | c[1] << 8 | (uint32_t)c[2] << 16;
        }
    }
}

typedef struct Score {
    uint32_t frame;
    int screen, off; // pixels more than 16 of 255 away in a channel
} Score;

static int Distance(uint32_t a, uint32_t b) {
    int most = 0;
    for (int s = 0; s < 24; s += 8) {
        const int d = abs((int)((a >> s) & 255) - (int)((b >> s) & 255));
        most = d > most ? d : most;
    }
    return most;
}

static void Picture(const char *folder, uint32_t frame, int screen) {
    char path[600];
    snprintf(path, sizeof path, "%s/%05u-%s.ppm", folder, frame, screen ? "bottom" : "top");
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        return;
    }
    fprintf(f, "P6\n768 192\n255\n");
    const uint32_t *ours = sOurs[screen], *theirs = sTheirs + screen * 256 * 192;
    for (int y = 0; y < 192; y++) {
        for (int x = 0; x < 768; x++) {
            const int i = y * 256 + (x & 255);
            const uint32_t c = x < 256 ? ours[i] : x < 512 ? theirs[i] : (uint32_t)Distance(ours[i], theirs[i]) * 0x010101u;
            fwrite((uint8_t[3]){(uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16)}, 1, 3, f);
        }
    }
    fclose(f);
}

static double Now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (f == NULL) {
        fprintf(stderr, "usage: %s <file.dosf> [picture folder]\n", argv[0]);
        return 2;
    }
    const char *folder = argc > 2 ? argv[2] : NULL;
    const char *layout = getenv("DOS_LAYOUT"), *worstEnv = getenv("DOS_WORST");
    const int worst = worstEnv ? atoi(worstEnv) : 6;
    if (layout == NULL) {
        layout = "1x";
    }
    if (!pc_memmap_init() || !pc_vram_init()) {
        fprintf(stderr, "the DS's memory could not be mapped\n");
        return 1;
    }
    if (dos_gpu_frame_open(NULL) == NULL) {
        return 1;
    }
    *(void **)&gl_ReadPixels = dos_gl_proc("glReadPixels");
    *(void **)&gl_PixelStorei = dos_gl_proc("glPixelStorei");

    static Score scores[20000];
    int count = 0, frames = 0;
    unsigned long long exact = 0, close = 0, near = 0, all = 0;
    double spent = 0;
    // Twice: the scores, then the pictures of the worst frames
    for (int pass = 0; pass < (folder ? 2 : 1); pass++) {
        rewind(f);
        while (Load(f)) {
            const double t0 = Now();
            dos_gpu_frame_plan();
            for (int sides = 0; sides < 2; sides++) {
                DosPlace places[2] = {{0, {0, 0, 256, 192}}, {1, {256, 0, 256, 192}}};
                int n = 2;
                if (!strcmp(layout, "big")) {
                    places[0] = (DosPlace){sides, {0, 0, 640, 480}};
                    n = 1;
                } else if (!strcmp(layout, "pip")) {
                    places[0] = (DosPlace){1, {0, 0, 640, 480}};
                    places[1] = (DosPlace){0, {472, 8, 160, 120}};
                } else if (!strcmp(layout, "int")) {
                    places[0] = (DosPlace){1, {64, 48, 512, 384}};
                    places[1] = (DosPlace){0, {496, 16, 128, 96}};
                }
                dos_gpu_frame_draw(places, n, sTheirs);
                spent += pass == 0 ? Now() - t0 : 0;
                gl_PixelStorei(0x0D05, 1);
                gl_ReadPixels(0, 0, WIN_W, WIN_H, 0x1908, 0x1401, sRead);
                for (int i = 0; i < n; i++) {
                    ReadScreen(&places[i]);
                }
                if (folder && pass == 0 && getenv("DOS_WINDOW") && atoi(getenv("DOS_WINDOW")) == (int)g_dos_frame.number) {
                    char path[600];
                    snprintf(path, sizeof path, "%s/window.ppm", folder);
                    FILE *w = fopen(path, "wb");
                    fprintf(w, "P6\n%d %d\n255\n", WIN_W, WIN_H);
                    for (int i = 0; i < WIN_W * WIN_H; i++) {
                        fwrite(sRead + ((WIN_H - 1 - i / WIN_W) * WIN_W + i % WIN_W) * 4, 1, 3, w);
                    }
                    fclose(w);
                }
                dos_gl_swap();
                if (n == 2) {
                    break;
                }
            }
            for (int s = 0; s < 2; s++) {
                if (pass == 1) {
                    for (int i = 0; i < worst && i < count; i++) {
                        if (scores[i].frame == g_dos_frame.number && scores[i].screen == s) {
                            Picture(folder, g_dos_frame.number, s);
                        }
                    }
                    continue;
                }
                int off = 0;
                for (int i = 0; i < 256 * 192; i++) {
                    const int d = Distance(sOurs[s][i], sTheirs[s * 256 * 192 + i]);
                    exact += d == 0;
                    close += d <= 8;
                    off += d > 16;
                    near += d <= 16;
                }
                all += 256 * 192;
                if (count < (int)(sizeof scores / sizeof scores[0])) {
                    scores[count++] = (Score){g_dos_frame.number, s, off};
                }
            }
            frames += pass == 0;
        }
        for (int i = 1; pass == 0 && i < count; i++) {
            for (int j = i; j > 0 && scores[j - 1].off < scores[j].off; j--) {
                const Score t = scores[j];
                scores[j] = scores[j - 1];
                scores[j - 1] = t;
            }
        }
    }
    if (frames == 0) {
        fprintf(stderr, "no frames\n");
        return 1;
    }
    printf("%s, %s: %d frames; %.3f%% of the pixels the same, %.3f%% within 8 of 255, %.3f%% within 16; %.2f ms a frame\n", argv[1],
           layout, frames, 100.0 * (double)exact / (double)all, 100.0 * (double)close / (double)all, 100.0 * (double)near / (double)all,
           spent * 1e3 / frames);
    printf("  software screens: A %llu, B %llu; %.1f tiles, %.1f pages, %.2f sprites decoded a frame, %.1f 2D draws; "
           "3D %.1f draws\n",
           g_dos_gpu_times.software[0], g_dos_gpu_times.software[1],
           (double)g_g2gl_stats.tileDecodes / (double)g_dos_gpu_times.frames,
           (double)g_g2gl_stats.pageUploads / (double)g_dos_gpu_times.frames,
           (double)g_g2gl_stats.spriteDecodes / (double)g_dos_gpu_times.frames,
           (double)g_g2gl_stats.draws / (double)g_dos_gpu_times.frames,
           (double)g_dos_gl_stats[1] / (double)g_dos_gpu_times.frames);
    int stencil = 0;
    void (*getInteger)(unsigned, int *);
    *(void **)&getInteger = dos_gl_proc("glGetIntegerv");
    if (getInteger != NULL) {
        getInteger(0x0D57, &stencil); // GL_STENCIL_BITS
    }
    printf("  %d stencil bits; %llu 3D pictures with translucent polygons of one ID over each other\n", stencil,
           g_dos_gl_stencil_frames);
    printf("  worst:");
    for (int i = 0; i < worst && i < count; i++) {
        printf(" %u %s %.2f%%", scores[i].frame, scores[i].screen ? "bottom" : "top", scores[i].off * 100.0 / 49152);
    }
    printf("\n");
    return 0;
}
