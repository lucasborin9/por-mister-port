// dos-mister: NitroSDK-PC's host on the MiSTer (M2).
#ifndef _GNU_SOURCE
#define _GNU_SOURCE // CPU_SET
#endif
//
// The host's software frame (256 x 384, both screens, ABGR8888) goes to the MiSTer presenter
// (port/mister/mister_present.c: Pinedra GL, HDMI/CRT layouts, the MiSTer's controller as an SDL virtual gamepad),
// and its mixed sound to /dev/MrAudio through the same file. NitroSDK-PC's host calls these from video.c and sound.c
// when built with -DDOS_MISTER (patches/nitrosdk-pc-por.patch). Turned on by DOS_MISTER_PINEDRA=1.
#include "gpu_frame.h"
#include "mister_present.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define DS_W 256
#define DS_H 192

// The DoS module's jump page (port/por_module/por_boot.c, docs/native-port-plan.md M4): just below ITCM, free in the
// DS's map and within one ARM or Thumb-2 branch of all of main RAM and ITCM, where the game's patched functions jump
// on to the module's C. Mapped before anything else, as the module has no system calls of its own.
#define DOS_JUMP_PAGE 0x01ff0000u
#define DOS_JUMP_PAGE_SIZE 0x8000u
#define POR_SETTING_TEST_ROOM 0x01ff1fc0u // 64 bytes, as por_boot.c reads them
#define POR_HOST_PORT_WRITE 0x01ff1fb8u   // the 3D port writer and the DMA catch-up, for por_boot.c's sprite quad
#define POR_SETTING_UNLOCK 0x01ff1fb4u    // POR_UNLOCK=1: the bonus modes unlocked, for por_boot.c
#define POR_HOST_COMMAND 0x01ff1fb0u      // a whole 3D command (pc_gpu3d_command), for por_boot.c's drawers

void pc_gpu3d_port_write(uintptr_t addr, uint32_t word);
void pc_dma_run_pending(void);
void pc_gpu3d_command(uint32_t command, uint32_t p0, uint32_t p1);

__attribute__((constructor)) static void MapJumpPage(void) {
    void *want = (void *)(uintptr_t)DOS_JUMP_PAGE;
    void *got = mmap(want, DOS_JUMP_PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (got != want) {
        fprintf(stderr, "dos-mister: mapping the jump page at %p failed\n", want);
        if (got != MAP_FAILED) {
            munmap(got, DOS_JUMP_PAGE_SIZE);
        }
        return;
    }
    // por-mister: the sprite quad of por_boot.c writes the 3D ports as the game's own stores do through gx_ports.c
    ((uintptr_t *)(uintptr_t)POR_HOST_PORT_WRITE)[0] = (uintptr_t)pc_gpu3d_port_write;
    ((uintptr_t *)(uintptr_t)POR_HOST_PORT_WRITE)[1] = (uintptr_t)pc_dma_run_pending;
    *(uintptr_t *)(uintptr_t)POR_HOST_COMMAND = (uintptr_t)pc_gpu3d_command;
    // por-mister: the module's libc has no environment, so its settings (POR_UNLOCK, POR_TEST_ROOM, por_boot.c) are
    // handed over here, at the end of the module's part of the page, which its jump slots don't reach
    const char *unlock = getenv("POR_UNLOCK");
    *(volatile uint32_t *)(uintptr_t)POR_SETTING_UNLOCK = unlock != NULL && unlock[0] == '1';
    const char *testRoom = getenv("POR_TEST_ROOM");
    if (testRoom != NULL) {
        snprintf((char *)(uintptr_t)POR_SETTING_TEST_ROOM, 64, "%s", testRoom);
    }
}

// DOS_NSP_FAKE_DISPLAY=1: the host goes the way it goes on the MiSTer, with nothing shown, for tests under qemu
static bool Fake(void) {
    static int fake = -1;
    if (fake < 0) {
        fake = getenv("DOS_NSP_FAKE_DISPLAY") != NULL;
    }
    return fake != 0;
}

bool dos_nsp_mister_active(void) {
    return Fake() || dos_mister_present_active();
}

// ABGR8888 (bytes R, G, B, A) to the presenter's ARGB8888 (bytes B, G, R, A)
static void Swizzle(uint32_t *out, const uint32_t *in) {
    for (int i = 0; i < DS_W * DS_H; i++) {
        uint32_t p = in[i];
        out[i] = (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
    }
}

unsigned int pc_lcd_frame_count(void);

static double Seconds(struct timeval t) {
    return (double)t.tv_sec + (double)t.tv_usec / 1e6;
}

static double Wall(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

static bool sGpuFrames; // the GPU draws the frames (gpu_frame.c)
static double sSwapped; // seconds spent in Pinedra's swap
static double sWaited;  // seconds the game's thread waited for the drawing
static unsigned int sLateFrames; // swaps that came more than a refresh and a half after the one before

// DOS_FRAME_LOG=<file>: a line a frame, to find the slow ones: when its swap was done, the CPU time of the game's
// thread since the frame before, its wait for the drawing, then the drawing's time and CPU time, and the swap's; then
// what the drawing did: its 2D and 3D times, the 3D's polygons, draws, texture uploads and their texels (thousands), the
// texture cache emptied, the stencil pass, and the 2D's tiles and sprites decoded
extern unsigned long long g_dos_gl_stats[4], g_dos_gl_stencil_frames, g_dos_gl_uploaded_texels, g_dos_gl_cache_flushes;
static struct {
    FILE *file;
    unsigned int frame;
    double game, waited;
} sLog;

static double ThreadCpu(void) {
    struct timespec now;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

// Every 5 seconds: the DS frames that passed, those shown, and the process's CPU time on all threads; with the GPU
// drawing, where the frames' time went, else how much of each screen isn't black
static void LogSpeed(const uint32_t *frame) {
    static double last, lastCpu, lastSwapped, lastWaited;
    static unsigned int lastFrames, shown, lastLate;
    static DosGpuTimes was;
    static G2glStats was2d;
    struct rusage use;
    double t = Wall();
    shown++;
    if (last != 0 && t - last < 5) {
        return;
    }
    getrusage(RUSAGE_SELF, &use);
    double cpu = Seconds(use.ru_utime) + Seconds(use.ru_stime);
    unsigned int frames = pc_lcd_frame_count();
    if (last != 0) {
        const double n = shown;
        fprintf(stderr, "[dos-speed] frame %u: %.1f DS frames/s, %.1f shown/s, %.1f ms CPU per shown frame", frames,
                (frames - lastFrames) / (t - last), n / (t - last), (cpu - lastCpu) * 1000 / n);
        if (sGpuFrames) {
            const DosGpuTimes *g = &g_dos_gpu_times;
            const G2glStats *d = &g_g2gl_stats;
            unsigned long long gaps, dropped;
            dos_mister_audio_stats(&gaps, &dropped);
            fprintf(stderr, "; sound gaps %llu dropped %llu", gaps, dropped);
            fprintf(stderr, "; of it 2D %.2f 3D %.2f plan %.2f take %.2f, swap %.2f, game waited %.2f ms, late %u; %.1f tiles %.1f pages %.1f sprites decoded "
                            "a frame, software A %llu B %llu\n",
                    (g->draw2d - was.draw2d) * 1000 / n, (g->draw3d - was.draw3d) * 1000 / n,
                    (g->plan - was.plan) * 1000 / n, (g->take - was.take) * 1000 / n,
                    (sSwapped - lastSwapped) * 1000 / n, (sWaited - lastWaited) * 1000 / n, sLateFrames - lastLate,
                    (double)(d->tileDecodes - was2d.tileDecodes) / n, (double)(d->pageUploads - was2d.pageUploads) / n,
                    (double)(d->spriteDecodes - was2d.spriteDecodes) / n, g->software[0] - was.software[0],
                    g->software[1] - was.software[1]);
        } else {
            int lit[2] = {0, 0};
            for (int i = 0; i < DS_W * DS_H * 2; i++) {
                lit[i >= DS_W * DS_H] += (frame[i] & 0xffffffu) != 0;
            }
            fprintf(stderr, ", lit %d%% %d%%\n", lit[0] * 100 / (DS_W * DS_H), lit[1] * 100 / (DS_W * DS_H));
        }
    }
    was = g_dos_gpu_times;
    was2d = g_g2gl_stats;
    lastSwapped = sSwapped;
    lastWaited = sWaited;
    lastLate = sLateFrames;
    last = t;
    lastCpu = cpu;
    lastFrames = frames;
    shown = 0;
}

// DOS_NSP_FAKE_DISPLAY=gpu: the frames go through the GPU's code with OpenGL calls that do nothing
static uintptr_t NoGl(void) { return 0; }
static void NoGenTextures(int n, unsigned *names) {
    static unsigned last;
    while (n-- > 0) {
        *names++ = ++last;
    }
}
// With DOS_GPU_SUM=<file> too, each frame's sum of what the GPU would be given goes there: textures, vertices, draws.
// The same run drawn another way (DOS_GPU_THREAD=0) has to give the same file
static uint32_t sSum;
static FILE *sSumFile;
static const uint8_t *sVertices;
static void Sum(const void *data, size_t size) {
    const uint8_t *p = data;
    for (size_t i = 0; i < size; i++) {
        sSum = (sSum ^ p[i]) * 16777619u;
    }
}
static void SumBind(unsigned target, unsigned name) { (void)target, Sum(&name, sizeof name); }
static void SumImage(unsigned target, int level, int kept, int w, int h, int border, unsigned format, unsigned type,
                     const void *data) {
    (void)target, (void)level, (void)kept, (void)border, (void)format, (void)type;
    if (data != NULL) {
        Sum(data, (size_t)w * (size_t)h * 4);
    }
}
static void SumSubImage(unsigned target, int level, int x, int y, int w, int h, unsigned format, unsigned type,
                        const void *data) {
    (void)target, (void)level, (void)format, (void)type;
    Sum((int[2]){x, y}, sizeof(int[2]));
    Sum(data, (size_t)w * (size_t)h * 4);
}
static void SumVertices(int size, unsigned type, int stride, const void *data) {
    (void)size, (void)type, (void)stride;
    sVertices = data;
}
static void SumDraw(unsigned mode, int count, unsigned type, const void *indices) {
    (void)mode, (void)type;
    for (int i = 0; i < count; i++) {
        Sum(sVertices + ((const uint16_t *)indices)[i] * 28, 28); // both renderers' vertices are 28 bytes
    }
}
static void EndSum(void) {
    static unsigned int frame;
    if (sSumFile != NULL) {
        fprintf(sSumFile, "%u %08x\n", ++frame, sSum);
        sSum = 2166136261u;
    }
}
static void *FakeGl(const char *name) {
    const char *file = getenv("DOS_GPU_SUM");
    if (file != NULL && sSumFile == NULL) {
        sSumFile = fopen(file, "w");
    }
    if (sSumFile != NULL) {
        void *sums = strcmp(name, "glBindTexture") == 0       ? (void *)SumBind
                     : strcmp(name, "glTexImage2D") == 0      ? (void *)SumImage
                     : strcmp(name, "glTexSubImage2D") == 0   ? (void *)SumSubImage
                     : strcmp(name, "glVertexPointer") == 0   ? (void *)SumVertices
                     : strcmp(name, "glDrawElements") == 0    ? (void *)SumDraw
                                                              : NULL;
        if (sums != NULL) {
            return sums;
        }
    }
    return strcmp(name, "glGenTextures") == 0 ? (void *)NoGenTextures : (void *)NoGl;
}
static bool FakeGpu(void) { return Fake() && strcmp(getenv("DOS_NSP_FAKE_DISPLAY"), "gpu") == 0; }

// ---- The drawing's own thread ----------------------------------------------------------------------------------
// The game and the host keep the first core busy; the second has little but Pinedra's driver to run. A frame is taken
// on the game's thread after its last line, then drawn and swapped here while the game goes on. One at a time: a frame
// not finished when the next is ready holds the game up, and so does the display when it isn't ready for the swap.
// DOS_GPU_THREAD=0 draws on the game's thread
static sem_t sStart, sDone;
static bool sThread, sDrawing; // sDrawing: the game's thread alone reads and writes it

static void DrawAndSwap(void) {
    static double lastSwap;
    const double begun = Wall(), cpu = sLog.file != NULL ? ThreadCpu() : 0;
    const DosGpuTimes times = g_dos_gpu_times;
    const G2glStats stats2d = g_g2gl_stats;
    unsigned long long stats3d[8];
    memcpy(stats3d, g_dos_gl_stats, sizeof g_dos_gl_stats);
    stats3d[4] = g_dos_gl_stencil_frames, stats3d[5] = g_dos_gl_uploaded_texels, stats3d[6] = g_dos_gl_cache_flushes;
    dos_gpu_frame_run();
    const double t0 = Wall();
    if (!FakeGpu()) {
        dos_mister_end();
    } else {
        EndSum();
    }
    const double done = Wall();
    sSwapped += done - t0;
    sLateFrames += lastSwap != 0 && done - lastSwap > 0.025;
    lastSwap = done;
    if (sLog.file != NULL) {
        fprintf(sLog.file, "%u,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%llu,%llu,%llu,%.1f,%llu,%llu,%llu,%llu\n", sLog.frame,
                done * 1e3, sLog.game * 1e3, sLog.waited * 1e3, (t0 - begun) * 1e3, (ThreadCpu() - cpu) * 1e3,
                (done - t0) * 1e3, (g_dos_gpu_times.draw2d - times.draw2d) * 1e3,
                (g_dos_gpu_times.draw3d - times.draw3d) * 1e3, g_dos_gl_stats[2] - stats3d[2],
                g_dos_gl_stats[1] - stats3d[1], g_dos_gl_stats[3] - stats3d[3],
                (double)(g_dos_gl_uploaded_texels - stats3d[5]) / 1000, g_dos_gl_cache_flushes - stats3d[6],
                g_dos_gl_stencil_frames - stats3d[4], g_g2gl_stats.tileDecodes - stats2d.tileDecodes,
                g_g2gl_stats.spriteDecodes - stats2d.spriteDecodes);
        if (sLog.frame % 600 == 0) {
            fflush(sLog.file);
        }
    }
}

// The palettes and OAM (2 KiB each) repeat every 2 KiB on the DS; the host can map memory only by 4 KiB pages, so the
// rest of each one's page is memory of its own. A write there would be lost: said once in the log, for a report to show.
// Looked at once a second
static void CheckPastPalettesAndOam(void) {
    static unsigned frames;
    static bool told;
    if (told || ++frames % 60 != 0) {
        return;
    }
    static const uintptr_t kPast[2] = {0x05000800u, 0x07000800u};
    for (int i = 0; i < 2; i++) {
        const volatile uint32_t *words = (const volatile uint32_t *)kPast[i];
        for (int w = 0; w < 0x800 / 4; w++) {
            if (words[w] != 0) {
                fprintf(stderr, "dos-mister: the game wrote past the %s, at %08x (on the DS, a mirror)\n",
                        i == 0 ? "palettes" : "OAM", (unsigned)(kPast[i] + 4 * w));
                told = true;
                return;
            }
        }
    }
}


// On the game's thread, once the last frame is drawn
static void LogFrame(void) {
    CheckPastPalettesAndOam();
    static double lastCpu, lastWaited;
    static bool tried;
    if (!tried) {
        tried = true;
        const char *file = getenv("DOS_FRAME_LOG");
        if (file != NULL && (sLog.file = fopen(file, "w")) != NULL) {
            setvbuf(sLog.file, NULL, _IOFBF, 1 << 16);
            fprintf(sLog.file, "frame,swapped_ms,game_cpu_ms,waited_ms,draw_ms,draw_cpu_ms,swap_ms,draw2d_ms,draw3d_ms,polygons,"
                                "draws3d,uploads,texels_k,cache_flushes,stencil,tiles,sprites\n");
        }
    }
    if (sLog.file != NULL) {
        const double cpu = ThreadCpu();
        sLog.frame = pc_lcd_frame_count();
        sLog.game = cpu - lastCpu;
        sLog.waited = sWaited - lastWaited;
        lastCpu = cpu;
        lastWaited = sWaited;
    }
}

static void Wait(sem_t *s) {
    while (sem_wait(s) != 0 && errno == EINTR) {
    }
}

// The calling thread on the second core. Pinedra's driver keeps the thread that opened it on core 0, the game's.
// MiSTer's main program fills core 1 with a polling loop, which yields to Pinedra's own threads by their priority
// (its dev.c, dev_thread_nice). Without the same one, a thread there loses half its time to it. The drawing thread and
// the host's geometry thread (por-mister) go there, the geometry thread above the drawing: the game waits for it at
// the vblank, while the drawing has a frame
void dos_nsp_mister_second_core(const char *what, int nice) {
    cpu_set_t second;
    CPU_ZERO(&second);
    CPU_SET(1, &second);
    sched_setaffinity(0, sizeof second, &second);
    if (setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), nice) != 0 && !Fake()) {
        fprintf(stderr, "dos-mister: the %s thread's priority stays as it is: %s\n", what, strerror(errno));
    }
}

static void *DrawThread(void *unused) {
    (void)unused;
    dos_nsp_mister_second_core("drawing", -10);
    for (;;) {
        Wait(&sStart);
        DrawAndSwap();
        sem_post(&sDone);
    }
    return NULL;
}

static void WaitDrawn(void) {
    if (sDrawing) {
        const double t0 = Wall();
        Wait(&sDone);
        sDrawing = false;
        sWaited += Wall() - t0;
    }
}

// A bank of 3D textures is about to be mapped elsewhere, for the game to write to
extern void (*pc_vram_texture_guard)(int bank);
bool dos_gl3d_bank_moves(int bank);
void dos_gl3d_track_banks(void);
static void GuardTextures(int bank) {
    if (!dos_gl3d_bank_moves(bank)) {
        WaitDrawn();
    }
}

static void OpenThread(void) {
    const char *want = getenv("DOS_GPU_THREAD");
    pthread_t thread;
    if ((want != NULL && strcmp(want, "0") == 0) || sysconf(_SC_NPROCESSORS_ONLN) < 2) {
        return;
    }
    sem_init(&sStart, 0, 0);
    sem_init(&sDone, 0, 0);
    if (pthread_create(&thread, NULL, DrawThread, NULL) != 0) {
        return;
    }
    pthread_detach(thread);
    sThread = true;
}

// The 3D engine's renderer when the GPU draws the frames: on the MiSTer unless DOS_GPU=0. NULL keeps the host's own
const struct Gpu3dRenderer *dos_nsp_mister_renderer(void) {
    const char *want = getenv("DOS_GPU");
    if ((want != NULL && strcmp(want, "0") == 0) || !(FakeGpu() || (!Fake() && dos_mister_present_active()))) {
        return NULL;
    }
    const struct Gpu3dRenderer *renderer = dos_gpu_frame_open(FakeGpu() ? FakeGl : dos_mister_gl_proc);
    sGpuFrames = renderer != NULL;
    if (sGpuFrames) {
        dos_gl3d_track_banks();
        pc_vram_texture_guard = GuardTextures;
        OpenThread();
    }
    fprintf(stderr, "dos-mister: the frames are drawn %s\n", !sGpuFrames ? "in software" : sThread ? "by the GPU, on a thread of its own" : "by the GPU");
    return renderer;
}

// After a frame's last line
void dos_nsp_mister_draw(const uint32_t *software) {
    if (!sGpuFrames) {
        return;
    }
    DosMisterPlace at[2] = {{1, 0, 0, 640, 480}, {0, 472, 8, 160, 120}};
    DosPlace places[2];
    const int count = FakeGpu() ? 2 : dos_mister_begin(at);
    for (int i = 0; i < count; i++) {
        places[i] = (DosPlace){at[i].screen, {at[i].x, at[i].y, at[i].w, at[i].h}};
    }
    WaitDrawn();
    LogFrame();
    const bool alone = dos_gpu_frame_take(places, count, software);
    if (!sThread) {
        DrawAndSwap();
        return;
    }
    sDrawing = true;
    sem_post(&sStart);
    if (!alone) {
        WaitDrawn();
    }
}

// A frame that doesn't come for this long means the game or the GPU's driver hangs
#define HANG_SECONDS 10
static _Atomic unsigned int sPresented;

static void PrintProc(const char *task, const char *file) {
    char path[300], text[200];
    snprintf(path, sizeof(path), "/proc/self/task/%s/%s", task, file);
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    const size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    text[strcspn(text, "\n")] = 0;
    fprintf(stderr, " %s [%s]", file, text);
}

// Ends a run that hangs, with what every thread is doing: which system call it sleeps in, and its CPU time. SIGUSR1
// adds where the game was (the host's crash.c)
static void *WatchFrames(void *unused) {
    (void)unused;
    unsigned int seen = sPresented;
    // By the clock: the profiler's signals (tools/pcprof.c) end a sleep early, and ten short ones could pass for 10 s
    for (double since = Wall(); Wall() - since < HANG_SECONDS;) {
        sleep(1);
        const unsigned int now = sPresented;
        if (now != seen) {
            since = Wall();
        }
        seen = now;
    }
    fprintf(stderr, "\ndos-mister: no new frame for %d s after frame %u, stopping. The threads:\n", HANG_SECONDS, seen);
    DIR *tasks = opendir("/proc/self/task");
    for (struct dirent *e; tasks != NULL && (e = readdir(tasks)) != NULL;) {
        if (e->d_name[0] != '.') {
            fprintf(stderr, "  %s", e->d_name);
            PrintProc(e->d_name, "wchan");
            PrintProc(e->d_name, "syscall");
            PrintProc(e->d_name, "stat");
            fprintf(stderr, "\n");
        }
    }
    kill(getpid(), SIGUSR1);
    sleep(5);
    _exit(1); // the main thread can't take the signal
}

void dos_nsp_mister_present(const uint32_t *frame) {
    if (sPresented++ == 0) {
        pthread_t watch;
        if (pthread_create(&watch, NULL, WatchFrames, NULL) == 0) {
            pthread_detach(watch);
        }
    }
    LogSpeed(frame);
    // DOS_PROFILE_FROM=<frame>, with tools/pcprof.c loaded: the samples count from that DS frame on
    static long profileFrom = -1;
    if (profileFrom < 0) {
        const char *from = getenv("DOS_PROFILE_FROM");
        profileFrom = from != NULL ? strtol(from, NULL, 10) : 0;
    }
    if (profileFrom > 0 && pc_lcd_frame_count() >= (unsigned long)profileFrom) {
        profileFrom = 0;
        fprintf(stderr, "[dos-speed] profile from frame %u\n", pc_lcd_frame_count());
        raise(SIGUSR2);
    }
    if (sGpuFrames) {
        return; // swapped by DrawAndSwap
    }
    if (Fake()) {
        // The frame's sum says whether anything is drawn; the first frame takes as long as Pinedra's start does
        static unsigned int count;
        uint32_t sum = 0;
        for (int i = 0; i < DS_W * DS_H * 2; i++) {
            sum = sum * 31 + (frame[i] & 0xffffffu);
        }
        if (count % 60 == 0) {
            fprintf(stderr, "[fake] shown %u sum %08x\n", count, sum);
        }
        if (count++ == 0) {
            nanosleep(&(struct timespec){2, 0}, NULL);
        }
        return;
    }
    static uint32_t top[DS_W * DS_H], bottom[DS_W * DS_H];
    Swizzle(top, frame);
    Swizzle(bottom, frame + DS_W * DS_H);
    dos_mister_present(top, DS_W, bottom, DS_W);
}

bool dos_nsp_mister_audio_on(void) {
    return dos_mister_audio_active();
}

void dos_nsp_mister_audio(const int16_t *frames, int count) {
    dos_mister_audio_write(frames, (uint32_t)count);
}

// The presenter's hooks into the recomp's frontend, unused here: engine A's split layers (the host composes the
// whole screen itself) and the recomp's save timer
unsigned dos_gpu2d_front_index(void) {
    return 0;
}

void dos_io_save_tick(void) {
}

// The recomp's GL 3D layer (port/mister/mister_3d.c) stays off: gpu_frame.c draws the 3D engine's polygons.
bool dos_mister_3d_active(void) {
    return false;
}

void dos_mister_3d_draw(int slot, float x, float y, float w, float h, int windowH, float darken) {
    (void)slot;
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    (void)windowH;
    (void)darken;
}

void dos_mister_3d_stats(unsigned long long *frames, unsigned long long *batches, unsigned long long *uploads) {
    *frames = *batches = *uploads = 0;
}
