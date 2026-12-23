// LD_PRELOAD measurement aid: counts the bytes and calls of memcpy, memmove and memset per calling address and
// prints the top callers at exit (as executable offsets, for addr2line). Run under qemu-arm with -E LD_PRELOAD=...
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS 4096
typedef struct { uintptr_t caller; unsigned long long bytes, calls; int kind; } Slot;
static Slot slots[SLOTS];
static void *(*real_memcpy)(void *, const void *, size_t);
static void *(*real_memmove)(void *, const void *, size_t);
static void *(*real_memset)(void *, int, size_t);
static int ready;

static void note(uintptr_t caller, size_t n, int kind) {
    uintptr_t h = (caller * 2654435761u + (uintptr_t)kind) & (SLOTS - 1);
    for (int i = 0; i < SLOTS; i++, h = (h + 1) & (SLOTS - 1)) {
        if (slots[h].caller == caller && slots[h].kind == kind) break;
        if (slots[h].caller == 0) { slots[h].caller = caller; slots[h].kind = kind; break; }
    }
    slots[h].bytes += n;
    slots[h].calls++;
}

static void init(void) {
    if (ready) return;
    *(void **)&real_memcpy = dlsym(RTLD_NEXT, "memcpy");
    *(void **)&real_memmove = dlsym(RTLD_NEXT, "memmove");
    *(void **)&real_memset = dlsym(RTLD_NEXT, "memset");
    ready = 1;
}

void *memcpy(void *d, const void *s, size_t n) {
    init();
    note((uintptr_t)__builtin_return_address(0), n, 0);
    return real_memcpy(d, s, n);
}
void *memmove(void *d, const void *s, size_t n) {
    init();
    note((uintptr_t)__builtin_return_address(0), n, 1);
    return real_memmove(d, s, n);
}
void *memset(void *d, int c, size_t n) {
    init();
    note((uintptr_t)__builtin_return_address(0), n, 2);
    return real_memset(d, c, n);
}

static int by_bytes(const void *a, const void *b) {
    const Slot *x = a, *y = b;
    return x->bytes < y->bytes ? 1 : x->bytes > y->bytes ? -1 : 0;
}

__attribute__((destructor)) static void report(void) {
    static Slot copy[SLOTS];
    for (int i = 0; i < SLOTS; i++) copy[i] = slots[i];
    qsort(copy, SLOTS, sizeof(Slot), by_bytes);
    static const char *kinds[3] = {"memcpy", "memmove", "memset"};
    for (int i = 0; i < 25 && copy[i].caller; i++) {
        Dl_info info;
        uintptr_t off = copy[i].caller;
        const char *obj = "?";
        if (dladdr((void *)copy[i].caller, &info) && info.dli_fname) {
            off = copy[i].caller - (uintptr_t)info.dli_fbase;
            obj = strrchr(info.dli_fname, '/') ? strrchr(info.dli_fname, '/') + 1 : info.dli_fname;
        }
        fprintf(stderr, "[memcount] %-7s %12llu bytes %10llu calls  %s+0x%lx\n", kinds[copy[i].kind], copy[i].bytes,
                copy[i].calls, obj, (unsigned long)off);
    }
}
