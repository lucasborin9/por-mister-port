// Tiny sampling profiler, loaded with LD_PRELOAD into an unmodified program.
// A SIGPROF timer (CPU time, all threads) records the interrupted program
// counter. At exit it writes the samples and the executable's load base, so the
// PCs can be symbolized on the PC with llvm-symbolizer and the unstripped binary.
// Bit 0 of a sample tells the core it ran on (0 or 1).
//   PCPROF_OUT=/path/samples.txt  PCPROF_HZ=1000  LD_PRELOAD=./libpcprof.so ./program
// SIGUSR2 clears the samples collected so far (the program raises it after
// startup, so only the measured window is kept); rusage is reported as a delta.
#define _GNU_SOURCE
#include <link.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <ucontext.h>

#define MAX_SAMPLES (1u << 21)
static uintptr_t* g_pcs;
static volatile uint32_t g_count;
static volatile uint32_t g_dropped;
static struct rusage g_ru0;
static volatile int g_resets;

static void on_prof(int sig, siginfo_t* info, void* uctx) {
    (void)sig; (void)info;
    const ucontext_t* uc = (const ucontext_t*)uctx;
#if defined(__arm__)
    uintptr_t pc = uc->uc_mcontext.arm_pc;
#elif defined(__x86_64__)
    uintptr_t pc = (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
#else
    uintptr_t pc = 0;
#endif
    pc = (pc & ~(uintptr_t)1) | (sched_getcpu() == 1);
    uint32_t i = __atomic_fetch_add(&g_count, 1, __ATOMIC_RELAXED);
    if (i < MAX_SAMPLES) g_pcs[i] = pc;
    else __atomic_fetch_add(&g_dropped, 1, __ATOMIC_RELAXED);
}

static int find_main_base(struct dl_phdr_info* info, size_t size, void* data) {
    (void)size;
    if (info->dlpi_name == NULL || info->dlpi_name[0] == '\0') {  // main executable
        *(uintptr_t*)data = (uintptr_t)info->dlpi_addr;
        return 1;
    }
    return 0;
}

static void on_reset(int sig) {
    (void)sig;
    __atomic_store_n(&g_count, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_dropped, 0, __ATOMIC_RELAXED);
    getrusage(RUSAGE_SELF, &g_ru0);
    g_resets++;
}

__attribute__((constructor)) static void pcprof_start(void) {
    g_pcs = (uintptr_t*)calloc(MAX_SAMPLES, sizeof(uintptr_t));
    if (!g_pcs) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK; // DoS's own threads have small stacks
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, NULL);
    signal(SIGUSR2, on_reset);
    const char* hz_env = getenv("PCPROF_HZ");
    long hz = hz_env ? strtol(hz_env, NULL, 10) : 1000;
    if (hz < 10) hz = 10;
    struct itimerval tv;
    tv.it_interval.tv_sec = 0;
    tv.it_interval.tv_usec = 1000000 / hz;
    tv.it_value = tv.it_interval;
    setitimer(ITIMER_PROF, &tv, NULL);
}

static void pcprof_stop(void);
// por-mister: for a program stopped by a signal, whose destructors don't run: the samples written now
void pcprof_flush(void) { pcprof_stop(); }

__attribute__((destructor)) static void pcprof_stop(void) {
    struct itimerval off;
    memset(&off, 0, sizeof off);
    setitimer(ITIMER_PROF, &off, NULL);
    if (!g_pcs) return;
    const char* path = getenv("PCPROF_OUT");
    FILE* f = fopen(path ? path : "pcprof.txt", "w");
    if (!f) return;
    uintptr_t base = 0;
    dl_iterate_phdr(find_main_base, &base);
    fprintf(f, "# base 0x%lx samples %u dropped %u resets %d\n", (unsigned long)base,
            g_count < MAX_SAMPLES ? g_count : MAX_SAMPLES, g_dropped, g_resets);
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0)
        fprintf(f, "# rusage user %.3f s sys %.3f s vol_ctxsw %ld invol_ctxsw %ld minflt %ld majflt %ld\n",
                (ru.ru_utime.tv_sec - g_ru0.ru_utime.tv_sec) + (ru.ru_utime.tv_usec - g_ru0.ru_utime.tv_usec) / 1e6,
                (ru.ru_stime.tv_sec - g_ru0.ru_stime.tv_sec) + (ru.ru_stime.tv_usec - g_ru0.ru_stime.tv_usec) / 1e6,
                ru.ru_nvcsw - g_ru0.ru_nvcsw, ru.ru_nivcsw - g_ru0.ru_nivcsw,
                ru.ru_minflt - g_ru0.ru_minflt, ru.ru_majflt - g_ru0.ru_majflt);
    // Shared-library mappings, to attribute PCs outside the executable.
    FILE* maps = fopen("/proc/self/maps", "r");
    if (maps) {
        char line[512];
        while (fgets(line, sizeof line, maps))
            if (strstr(line, " r-xp ") || strstr(line, " r-xs ")) fprintf(f, "# map %s", line);
        fclose(maps);
    }
    const uint32_t n = g_count < MAX_SAMPLES ? g_count : MAX_SAMPLES;
    for (uint32_t i = 0; i < n; ++i) fprintf(f, "%lx\n", (unsigned long)g_pcs[i]);
    fclose(f);
}
