// dos-mister: what the DoS module needs from a runtime that it has no C library for.

#include <stdarg.h>
#include <stdio.h>

// The SDK's printf family, which NitroSDK-PC's SDK layer uses for its log lines. The game's own copies aren't named in
// the decomp yet, so the module's C library stands in
int OS_VSNPrintf(char *dst, size_t len, const char *fmt, va_list args) {
    return vsnprintf(dst, len, fmt, args);
}

int OS_VSPrintf(char *dst, const char *fmt, va_list args) {
    return vsprintf(dst, fmt, args);
}

int OS_SNPrintf(char *dst, size_t len, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(dst, len, fmt, args);
    va_end(args);
    return n;
}

int OS_SPrintf(char *dst, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vsprintf(dst, fmt, args);
    va_end(args);
    return n;
}

// The ARM runtime's division by zero, which in libgcc calls raise(): a module imports nothing. The DS has no division
// fault, and nothing relies on the result, so it gives 0
int __aeabi_idiv0(int r) {
    (void)r;
    return 0;
}

long long __aeabi_ldiv0(long long r) {
    (void)r;
    return 0;
}
