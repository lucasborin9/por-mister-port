// dos-mister M2: a stand-in game module for checking NitroSDK-PC's host on the MiSTer. Nothing from any game: it
// talks to the host's table (include/nitrosdk_pc/host_api.h) directly, without an SDK layer.
//   top screen (engine A): a striped background scrolling left, and a 16x16 square moved with the D-pad
//   bottom screen (engine B): its backdrop turns a colour of its own for each button held
//   A held: a 440 Hz square wave on PSG channel 8; B held: 880 Hz
// It logs the frame count, the buttons and the time per frame once a second.
#include "nitrosdk_pc/host_api.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

static const PcHostApi *H;

#define REG8(a) (*(volatile u8 *)H->hw_reg(a))
#define REG16(a) (*(volatile u16 *)H->hw_reg(a))
#define REG32(a) (*(volatile u32 *)H->hw_reg(a))

// Memory the host maps at the DS's own addresses (host/memmap.c)
#define BG_PAL_A ((volatile u16 *)0x05000000)
#define OBJ_PAL_A ((volatile u16 *)0x05000200)
#define BG_PAL_B ((volatile u16 *)0x05000400)
#define OAM_A ((volatile u16 *)0x07000000)
#define VRAM_BG_A ((volatile u16 *)0x06000000)
#define VRAM_OBJ_A ((volatile u16 *)0x06400000)

#define KEY_A 0x001
#define KEY_B 0x002
#define KEY_SELECT 0x004
#define KEY_START 0x008
#define KEY_RIGHT 0x010
#define KEY_LEFT 0x020
#define KEY_UP 0x040
#define KEY_DOWN 0x080
#define KEY_R 0x100
#define KEY_L 0x200

#define SOUND_CLOCK 16756991u
#define PSG_CH 8
#define CH_REG(ch, off) (0x04000400u + (ch) * 0x10u + (off))

static u16 Rgb(int r, int g, int b) {
    return (u16)(r | (g << 5) | (b << 10));
}

// The ARM runtime's division by zero, which in libgcc calls raise(): a module imports nothing, so it gives 0 here
int __aeabi_idiv0(int r) {
    (void)r;
    return 0;
}

long long __aeabi_ldiv0(long long r) {
    (void)r;
    return 0;
}

int nitrosdk_pc_module_init(const PcHostApi *host) {
    H = host;
    return host->version == PC_HOST_API_VERSION;
}

static void Log(const char *prefix, u32 a, u32 b, u32 c) {
    char line[96];
    char *p = line;
    const u32 v[3] = {a, b, c};
    for (const char *s = prefix; *s;) {
        *p++ = *s++;
    }
    for (int i = 0; i < 3; i++) {
        *p++ = ' ';
        char digits[10];
        int n = 0;
        u32 x = v[i];
        do {
            digits[n++] = (char)('0' + x % 10);
            x /= 10;
        } while (x);
        while (n) {
            *p++ = digits[--n];
        }
    }
    *p = 0;
    H->log(line);
}

static void SetupVideo(void) {
    REG16(0x04000304) = 0x820f; // POWCNT1: LCDs, both 2D engines, 3D; engine A on the top screen
    REG8(0x04000240) = 0x81;    // VRAM A: engine A's BG at 0x06000000
    REG8(0x04000241) = 0x82;    // VRAM B: engine A's OBJ at 0x06400000
    // Engine A: mode 0, BG0 and sprites on, sprites mapped 1D 32 KiB
    REG32(0x04000000) = 0x00011110;
    REG16(0x04000008) = (1 << 2) | (2 << 8); // BG0: 16 colours, tiles at 0x4000, map at 0x1000, 256x256
    // Engine B: no layers, just its backdrop
    REG32(0x04001000) = 0x00010000;

    BG_PAL_A[0] = Rgb(2, 2, 6);
    for (int k = 1; k < 8; k++) {
        BG_PAL_A[k] = Rgb((k * 9) & 31, (k * 5 + 8) & 31, (31 - k * 4) & 31);
    }
    // Tiles 1..7 at 0x06004000, each one solid colour k (4 bits a pixel, 32 bytes a tile)
    volatile u16 *tiles = VRAM_BG_A + 0x4000 / 2;
    for (int k = 1; k < 8; k++) {
        u16 fill = (u16)(k * 0x1111);
        for (int i = 0; i < 16; i++) {
            tiles[k * 16 + i] = fill;
        }
    }
    // Map at 0x06001000: diagonal stripes, 4 tiles wide
    volatile u16 *map = VRAM_BG_A + 0x1000 / 2;
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 32; x++) {
            map[y * 32 + x] = (u16)(1 + ((x + y) / 4) % 7);
        }
    }
    // The square: four tiles of colour 1, white
    OBJ_PAL_A[1] = Rgb(31, 31, 31);
    for (int i = 0; i < 4 * 16; i++) {
        VRAM_OBJ_A[i] = 0x1111;
    }
    for (int i = 0; i < 128; i++) {
        OAM_A[i * 4 + 0] = 0x0200; // hidden
        OAM_A[i * 4 + 1] = 0;
        OAM_A[i * 4 + 2] = 0;
    }
}

static void SetupSound(void) {
    H->sound_write(0x04000500, 0x807f, 2); // SOUNDCNT: on, master volume 127
}

static void Tone(u32 hz) {
    static u32 playing;
    if (hz == playing) {
        return;
    }
    playing = hz;
    H->sound_advance(H->time_ns());
    if (hz == 0) {
        H->sound_write(CH_REG(PSG_CH, 0), 0, 4);
        return;
    }
    u32 period = SOUND_CLOCK / (8u * hz);
    H->sound_write(CH_REG(PSG_CH, 8), (0x10000u - period) & 0xffff, 2);
    // Volume 100, pan centre, duty 4/8, PSG, started
    H->sound_write(CH_REG(PSG_CH, 0), 100u | (64u << 16) | (3u << 24) | (3u << 29) | (1u << 31), 4);
}

static const u16 kButtonColour[10] = {
    0x001f, 0x03e0, 0x7c00, 0x7fe0, 0x03ff, 0x7c1f, 0x4210, 0x2d7f, 0x56b5, 0x1cee,
};

void NitroMain(void) {
    SetupVideo();
    SetupSound();
    int x = 120, y = 88;
    u32 scroll = 0;
    u32 frame = 0;
    unsigned long long last = H->time_ns(), worst = 0;
    H->log("nsp test module: running");
    for (;;) {
        u16 keys = (u16)(~REG16(0x04000130) & 0x3ff);
        if (keys & KEY_LEFT) x -= 2;
        if (keys & KEY_RIGHT) x += 2;
        if (keys & KEY_UP) y -= 2;
        if (keys & KEY_DOWN) y += 2;
        x = x < 0 ? 0 : x > 240 ? 240 : x;
        y = y < 0 ? 0 : y > 176 ? 176 : y;
        OAM_A[0] = (u16)(y & 0xff);              // square shape, shown
        OAM_A[1] = (u16)((x & 0x1ff) | (1 << 14)); // 16x16
        OAM_A[2] = 0;
        REG16(0x04000010) = (u16)(scroll++ & 0x1ff); // BG0HOFS

        u16 backdrop = Rgb(4, 4, 4);
        for (int b = 0; b < 10; b++) {
            if (keys & (1 << b)) {
                backdrop = kButtonColour[b];
                break;
            }
        }
        BG_PAL_B[0] = backdrop;
        Tone((keys & KEY_A) ? 440 : (keys & KEY_B) ? 880 : 0);

        // To the next vblank
        u32 before = H->frame_count();
        while (H->frame_count() == before) {
            H->hw_wait(H->time_ns() + 20000000ull);
        }
        unsigned long long now = H->time_ns();
        if (now - last > worst) {
            worst = now - last;
        }
        last = now;
        if (++frame % 60 == 0) {
            Log("nsp test module: frame, keys, worst frame us", frame, keys, (u32)(worst / 1000));
            worst = 0;
        }
    }
}
