// por-mister: the host's clock from the Cortex-A9's global timer. On the MiSTer every SDL_GetTicksNS is a system call
// (the A9 has no timer the kernel's vDSO can read), and the host reads the clock at each access to a timer or display
// register: ~3 % of the game's core in a heavy room. The global timer is a 64-bit counter the two cores share, read
// here through /dev/mem. Its rate is measured against the kernel's clock at start. DOS_FAST_CLOCK=0 keeps
// SDL_GetTicksNS, as does anything unexpected (no /dev/mem, the timer stopped, an odd rate)
#include <SDL3/SDL.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

extern uint64_t (*pc_stream_clock)(void);

#define SCU_BASE 0xFFFEC000u // the A9's private peripherals on the Cyclone V
#define GLOBAL_TIMER 0x200u

static volatile const uint32_t *sTimer; // counter low, high, control
static uint64_t sBaseTicks, sBaseNs;
static uint64_t sMult; // ns per tick << 24

static uint64_t Ticks(void) {
    uint32_t hi, lo;
    do {
        hi = sTimer[1];
        lo = sTimer[0];
    } while (sTimer[1] != hi);
    return (uint64_t)hi << 32 | lo;
}

static uint64_t FastNs(void) {
    uint64_t d = Ticks() - sBaseTicks;
    // d * sMult >> 24 in 64 bits: the counter's high and low halves apart
    return sBaseNs + (((d >> 32) * sMult) << 8) + (((d & 0xffffffffu) * sMult) >> 24);
}

__attribute__((constructor)) static void OpenFastClock(void) {
    const char *want = getenv("DOS_FAST_CLOCK");
    if (want != NULL && strcmp(want, "0") == 0) {
        return;
    }
    int fd = open("/dev/mem", O_RDONLY | O_SYNC);
    if (fd < 0) {
        return;
    }
    void *page = mmap(NULL, 0x1000, PROT_READ, MAP_SHARED, fd, SCU_BASE);
    close(fd);
    if (page == MAP_FAILED) {
        return;
    }
    sTimer = (volatile const uint32_t *)((const char *)page + GLOBAL_TIMER);
    if (!(sTimer[2] & 1u)) {
        fprintf(stderr, "dos-mister: the A9's global timer is stopped; the clock stays the kernel's\n");
        munmap(page, 0x1000);
        return;
    }
    uint64_t t0 = SDL_GetTicksNS(), c0 = Ticks();
    SDL_DelayPrecise(100 * 1000 * 1000);
    uint64_t t1 = SDL_GetTicksNS(), c1 = Ticks();
    double rate = (double)(c1 - c0) * 1e9 / (double)(t1 - t0);
    if (rate < 10e6 || rate > 2e9) {
        fprintf(stderr, "dos-mister: the A9's global timer runs at %.0f Hz; the clock stays the kernel's\n", rate);
        munmap(page, 0x1000);
        return;
    }
    sMult = (uint64_t)(1e9 * 16777216.0 / rate + 0.5);
    sBaseTicks = c1;
    sBaseNs = t1;
    pc_stream_clock = FastNs;
    // A check that the two clocks agree
    SDL_DelayPrecise(20 * 1000 * 1000);
    int64_t apart = (int64_t)(FastNs() - SDL_GetTicksNS());
    fprintf(stderr, "dos-mister: the clock is the A9's global timer at %.3f MHz (%+lld ns from the kernel's after 20 ms)\n",
            rate / 1e6, (long long)apart);
}
